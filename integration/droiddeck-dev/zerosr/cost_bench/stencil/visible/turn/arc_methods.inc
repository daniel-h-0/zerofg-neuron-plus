  VkPipeline arc_gate_ = VK_NULL_HANDLE;
  VkPipeline arc_fit_ = VK_NULL_HANDLE, arc_check_ = VK_NULL_HANDLE;
  VkPipeline arc_store_ = VK_NULL_HANDLE, arc_rgba_ = VK_NULL_HANDLE;

  void DestroyArc() {
    arc_ready_ = false;
    for (VkPipeline* pipe : {&arc_gate_, &arc_fit_, &arc_check_, &arc_store_, &arc_rgba_}) {
      if (*pipe) dispatch_.destroy_pipeline(vulkan_.device, *pipe, vulkan_.allocator);
      *pipe = VK_NULL_HANDLE;
    }
  }

  void BuildArc() {
    if (!product_ || !cmd_dispatch_indirect_ || levels_.size() <= 4 ||
        width_ != PictureW() || height_ != PictureH() ||
        !((width_ == 1280 && height_ == 720) || (width_ == 1920 && height_ == 1080))) return;
    const auto cut = P(Stage::kCut).layout, final = P(Stage::kFinal).layout;
    bool ready = CreatePipeline(cut, zerofg_df_arc_gate_spv, sizeof(zerofg_df_arc_gate_spv), 0, 0, &arc_gate_) &&
                 CreatePipeline(cut, zerofg_df_arc_fit_spv, sizeof(zerofg_df_arc_fit_spv), 0, 0, &arc_fit_) &&
                 CreatePipeline(final, zerofg_df_arc_check_spv, sizeof(zerofg_df_arc_check_spv), 0, 0, &arc_check_) &&
                 CreatePipeline(final, zerofg_df_arc_store_spv, sizeof(zerofg_df_arc_store_spv), 0, 0, &arc_store_);
#ifdef ZFG_DF_DIRECT_RGBA8
    ready = ready && CreatePipeline(final, zerofg_df_arc_rgba_spv, sizeof(zerofg_df_arc_rgba_spv), 0, 0, &arc_rgba_);
#endif
    if (!ready) DestroyArc();
  }

  // Three unused words after the retained correlation have room for
  // one indirect dispatch. Never overwrite these while the command
  // processor can still be reading an earlier phase's arguments.
  void ArcBarrier(VkCommandBuffer cmd) {
    const auto stages = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT;
    const auto access = VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT | VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT;
    MemoryBarrier(cmd, stages, access, stages, access);
  }

  void ArcIndirect(VkCommandBuffer cmd, Stage stage, uint32_t set, const Push& push, VkPipeline pipeline,
                   bool check = false) {
    Pass& pass = P(stage);
    dispatch_.cmd_bind_pipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
    dispatch_.cmd_bind_descriptor_sets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pass.layout, 0, 1, &pass.sets[set + pass.stride * slot_], 0, nullptr);
    dispatch_.cmd_push_constants(cmd, pass.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
    const auto offset = check ? TileFlagBytes() + 36 * sizeof(uint32_t) : 2 * TileFlagBytes() + sizeof(uint32_t);
    cmd_dispatch_indirect_(cmd, clean_.buffer(), kHeaderBytes + offset);
  }

  void Arc(VkCommandBuffer cmd, bool first, bool write_direct) {
    // A flow-only record prepares no indirect arguments. A later picture
    // may reuse the flow, but it must never dispatch stale arguments.
    if (!arc_fit_ || cut_policy_ != CutPolicy::kCurrent || (!first && !arc_ready_)) return;
    Push task{};
    task.a[3] = int32_t(TileFlagBytes() / sizeof(uint32_t));
    task.b[0] = int32_t(PictureW());
    task.b[1] = int32_t(PictureH());
    task.p[0] = phase_;
    ArcBarrier(cmd);
    if (first) {
      Dispatch(cmd, Stage::kCut, PyramidSet(4), &task, sizeof(task), 1, 1, 1, arc_fit_);
      ArcBarrier(cmd);
      task.a[0] = int32_t(levels_[4].w);
      task.a[1] = int32_t(levels_[4].h);
      task.a[2] = 1;
      task.b[2] = 16;
      ArcIndirect(cmd, Stage::kCut, PyramidSet(4), task, arc_fit_);
      ArcBarrier(cmd);
      Dispatch(cmd, Stage::kCut, PyramidSet(4), &task, sizeof(task), 1, 1, 1, arc_gate_);
      ArcBarrier(cmd);
      for (int level = 4; level > 0; --level) {
        task.a[0] = int32_t(levels_[level].w);
        task.a[1] = int32_t(levels_[level].h);
        task.a[2] = 6 - level;
        task.b[2] = 1 << level;
        ArcIndirect(cmd, Stage::kCut, PyramidSet(level), task, arc_fit_);
        ArcBarrier(cmd);
      }
    }
    task.a[0] = task.b[0];
    task.a[1] = task.b[1];
    task.b[2] = 1;
    if (first) {
      ArcIndirect(cmd, Stage::kFinal, 0, task, arc_check_, true);
      ArcBarrier(cmd);
      arc_ready_ = true;
    }
    VkPipeline store = arc_store_;
#ifdef ZFG_DF_DIRECT_RGBA8
    if (write_direct && output_format_ == VK_FORMAT_R8G8B8A8_UNORM) store = arc_rgba_;
#endif
    ArcIndirect(cmd, Stage::kFinal, 0, task, store);
    ArcBarrier(cmd);
  }
