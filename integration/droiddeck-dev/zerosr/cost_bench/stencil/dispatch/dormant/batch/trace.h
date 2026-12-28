    static std::map<std::pair<int, uintptr_t>, size_t> labels;
    static auto id = [](int kind, auto handle) {
        if (!handle) return size_t(0);
        return labels.emplace(std::make_pair(kind, uintptr_t(handle)), labels.size() + 1).first->second;
    };
    static FILE* file=std::fopen("bindings", "w");
    MUST(file && !m && !c && n>0 && n<=24);
    std::fprintf(stderr,"bind %u\n",n);
    for(uint32_t i=0;i<n;++i){
        const auto& w=r[i];
        MUST(w.sType==VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET && !w.pNext && w.dstSet && !w.dstArrayElement &&
             w.descriptorCount==1 && !w.pTexelBufferView);
        std::fprintf(file,"%zu %u %d ",id(0,w.dstSet),w.dstBinding,int(w.descriptorType));
        if (w.descriptorType == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER) {
            MUST(w.pBufferInfo && !w.pImageInfo && w.pBufferInfo->buffer);
            auto& b=*w.pBufferInfo;
            std::fprintf(file,"%zu %llu %llu\n",id(1,b.buffer),(unsigned long long)b.offset,(unsigned long long)b.range);
        } else {
            MUST(!w.pBufferInfo && w.pImageInfo && w.pImageInfo->imageView);
            auto& s=*w.pImageInfo;
            MUST((w.descriptorType==VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER && s.sampler) ||
                 (w.descriptorType==VK_DESCRIPTOR_TYPE_STORAGE_IMAGE && !s.sampler));
            // Sequence the handle labels explicitly.
            size_t sampler = id(2,s.sampler), view = id(3,s.imageView);
            std::fprintf(file,"%zu %zu %d\n",sampler,view,int(s.imageLayout));
        }
    }
