"""Exercise the offscreen probe against a known Vulkan ICD and validation layer."""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile

FIELDS = set("v code turnip api driver grid fg backend samples changed mid left right ms".split())


def run(binary, args, expected, validation):
    env=dict(os.environ)
    if validation:
        env.update(VK_LOADER_DEBUG='layer', VK_INSTANCE_LAYERS='VK_LAYER_KHRONOS_validation',
                   VK_LAYER_ENABLES='VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT')
    child=subprocess.run([binary, *args],env=env,capture_output=True,text=True,timeout=20)
    if child.returncode==77 and '--split' in args and 'skip --split:' in child.stderr:
        print(child.stderr.strip())
        return None
    if validation:
        log=child.stdout+'\n'+child.stderr
        if 'Inserted device layer "VK_LAYER_KHRONOS_validation"' not in log:
            raise ValueError('Vulkan validation layer was not active')
        issue=re.search('VUID-|SYNC-HAZARD|Validation Error|UNASSIGNED-|error:',log,re.I)
        if issue:
            raise ValueError(f"{binary.name} {args}\n{log[issue.start():issue.start()+2800]}")
    assert child.returncode==expected, (binary,args,child.returncode,child.stdout,child.stderr[-1200:])
    return child.stdout


def check(binary, args, expected, *, validation=False):
    stdout=run(binary,args,expected,validation)
    assert stdout.count('\n')==1 and len(stdout)<=384
    report=json.loads(stdout)
    assert set(report)==FIELDS and all(type(x) is int and 0<=x<2**32 for x in report.values())
    assert report['code']==expected and report['v']==1
    print(binary.name, ' '.join(args[:1]),stdout.rstrip())
    return report


def rc7_driver_fixture(code, adapt):
    """Keep the affected driver and its neighbors eligible for the revised shader."""
    code=adapt(code,'uint32_t indirect = 0;', '''uint32_t indirect = 0;
enum class Driver { Native, Fault, Vendor, Device, Version, Turnip, Unset, Missing };
Driver simulated = Driver::Native;

void Identity(VkPhysicalDeviceProperties* p) {
  if (simulated == Driver::Native) return;
  p->vendorID = 0x5143u + (simulated == Driver::Vendor);
  p->deviceID = 0x43050a01u + (simulated == Driver::Device);
  p->driverVersion = 0x802a4035u + (simulated == Driver::Version);
}
VKAPI_ATTR void VKAPI_CALL Properties2(VkPhysicalDevice gpu, VkPhysicalDeviceProperties2* props) {
  vkGetPhysicalDeviceProperties2(gpu, props);
  Identity(&props->properties);
  for (auto* p = static_cast<VkBaseOutStructure*>(props->pNext); p; p = p->pNext) {
    if (p->sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES) continue;
    auto* d = reinterpret_cast<VkPhysicalDeviceDriverProperties*>(p);
    d->driverID = simulated == Driver::Unset ? VkDriverId{} :
                  simulated == Driver::Turnip ? VK_DRIVER_ID_MESA_TURNIP : VK_DRIVER_ID_QUALCOMM_PROPRIETARY;
  }
}''')
    code=adapt(code,'  vkGetPhysicalDeviceProperties(gpu, props);', '''  vkGetPhysicalDeviceProperties(gpu, props);
  Identity(props);''')
    code=adapt(code,'  return vkGetInstanceProcAddr(i, name);', '''  if (simulated != Driver::Native && !std::strcmp(name, "vkGetPhysicalDeviceProperties2"))
    return simulated == Driver::Missing ? nullptr : PFN_vkVoidFunction(Properties2);
  return vkGetInstanceProcAddr(i, name);''')
    return adapt(code,'  auto fg = source ? nullptr : zerofg::Interpolator::Create(info);', '''  for (auto variant : {Driver::Fault, Driver::Vendor, Driver::Device, Driver::Version,
                       Driver::Turnip, Driver::Unset, Driver::Missing}) {
    simulated = variant;
    for (auto mode : {zerofg::Mode::kZero, zerofg::Mode::kReallyZero}) {
      auto options = info;
      options.mode = mode;
      auto status = zerofg::Status::kInvalidArgument;
      auto check = zerofg::Interpolator::Create(options, &status);
      REQUIRE(check && status == zerofg::Status::kSuccess);
    }
  }
  simulated = Driver::Native;
  auto fg = source ? nullptr : zerofg::Interpolator::Create(info);''')


def cache_fixture(code, adapt):
    """Alternate a live cache and null on successive ReallyZero creations.

    The interception checks that the engine asks again for each call, uses
    precisely that answer on the same device and leaves destruction to us.
    """
    code=adapt(code,'VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL DeviceFn', '''VkPipelineCache ownedCache;
VkDevice owner;
uint32_t requests, creates;
VkPipelineCache Borrow(VkDevice device) {
  REQUIRE(device == owner && requests == creates);
  return (++requests & 1) ? ownedCache : VK_NULL_HANDLE;
}
VKAPI_ATTR VkResult VKAPI_CALL CreatePipelines(VkDevice device, VkPipelineCache cache,
    uint32_t count, const VkComputePipelineCreateInfo* info, const VkAllocationCallbacks* allocator,
    VkPipeline* pipelines) {
  REQUIRE(device == owner && requests == creates + 1);
  REQUIRE(cache == ((requests & 1) ? ownedCache : VK_NULL_HANDLE));
  ++creates;
  return vkCreateComputePipelines(device, cache, count, info, allocator, pipelines);
}
void ReleaseCache(VkDevice device) {
  REQUIRE(device == owner && creates >= 2 && requests == creates);
  size_t bytes = 0;
  REQUIRE(vkGetPipelineCacheData(device, ownedCache, &bytes, nullptr) == VK_SUCCESS && bytes);
  vkDestroyPipelineCache(device, ownedCache, nullptr);
}
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL DeviceFn''')
    code=adapt(code,'  if (!std::strcmp(name, "vkCmdDispatchIndirect"))', '''  if (!std::strcmp(name, "vkCreateComputePipelines")) return PFN_vkVoidFunction(CreatePipelines);
  if (!std::strcmp(name, "vkCmdDispatchIndirect"))''')
    code=adapt(code,'  info.capabilities.effective_api_version =', '''  owner = device;
  VkPipelineCacheCreateInfo cacheInfo{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
  REQUIRE(vkCreatePipelineCache(device, &cacheInfo, nullptr, &ownedCache) == VK_SUCCESS);
  REQUIRE(info.vulkan.pipeline_cache == nullptr);
  info.vulkan.pipeline_cache = Borrow;
  info.capabilities.effective_api_version =''')
    return code.replace('vkDestroyDevice(device, nullptr);', 'ReleaseCache(device); vkDestroyDevice(device, nullptr);')


def batch_fixture(code, adapt, *, layered=False):
    """Use the pinned fixture's device, pattern and teardown, with no barriers
    or readback inside the four-image batch. Every phase has its own output.
    """
    code=adapt(code,'bool source = false,','bool drop = false, crop = false, packed = false, blit = false, source = false,')
    code=adapt(code,'if (!source &&', '''if (!std::strcmp(argv[i], "--drop")) drop = true;
    else if (!std::strcmp(argv[i], "--crop")) crop = true;
    else if (!std::strcmp(argv[i], "--packed")) packed = true;
    else if (!std::strcmp(argv[i], "--blit")) blit = true;
    else if (!source &&''')
    code=adapt(code,'const auto format = hud ?', 'const auto format = (crop || packed) ?')
    code=adapt(code,'const int count = split ? 7 : (hud ? 5 : 3);', 'const int count = 6;')
    code=adapt(code,'output = k == 2 || k >= 5;', 'output = k >= 2;')
    code=adapt(code,'if (k == 6) im.usage', '''if (crop && !output) {
      im.width += 8;
      im.active_rect = {0, 0, w, h};
    }
    if (blit && output) im.usage''')
    code=adapt(code,'VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL DeviceFn', '''// Track discarded pyramid and flow images in the ReallyZero batch.
uint32_t discards;
VKAPI_ATTR void VKAPI_CALL Barrier(VkCommandBuffer cmd, const VkDependencyInfo* deps) {
  for (uint32_t i = 0; i < deps->imageMemoryBarrierCount; ++i) {
    const auto& b = deps->pImageMemoryBarriers[i];
    if (b.oldLayout == VK_IMAGE_LAYOUT_UNDEFINED &&
        b.dstAccessMask == (VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT | VK_ACCESS_2_SHADER_SAMPLED_READ_BIT)) ++discards;
  }
  vkCmdPipelineBarrier2(cmd, deps);
}
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL DeviceFn''')
    code=adapt(code,'  if (!std::strcmp(name, "vkCmdFillBuffer"))', '''  if (!std::strcmp(name, "vkCmdPipelineBarrier2")) return PFN_vkVoidFunction(Barrier);
  if (!std::strcmp(name, "vkCmdFillBuffer"))''')
    first=code.index('  zerofg::Interpolator::HudPlanes overlay')
    end=code.index('  REQUIRE(indirect ', first)
    # Only ReallyZero implements discard recovery. RC7 must still order the
    # base image and fallback blit between consecutive phases in one buffer.
    abandoned = '' if layered else '''    for (int policy = 0; drop && (k == 0 || k == 3) && policy < 3; ++policy) {
      // Record into an independent buffer and abandon it. At k=3 the
      // earlier command buffer already references three of the five
      // descriptor slots. Failing to rewind would clobber a live set.
      VkCommandBuffer scratch;
      REQUIRE(vkAllocateCommandBuffers(device, &cai, &scratch) == VK_SUCCESS);
      REQUIRE(vkBeginCommandBuffer(scratch, &begin) == VK_SUCCESS);
      auto old_indirect = indirect;
      // Exercise the default and both opt-ins at each drop point.
      if (policy == 0) fg->BeginReallyZeroBatch();
      else if (policy == 1) fg->BeginReallyZeroNearestBatch();
      else fg->BeginReallyZeroCutBatch();
      for (int p = 0; p < (k ? 2 : 3); ++p) {
        REQUIRE(fg->Interpolate(scratch, k + p, a, b, 0.25f * (p + 1), images[p + 2]) == zerofg::Status::kSuccess);
      }
      REQUIRE(vkEndCommandBuffer(scratch) == VK_SUCCESS);
      vkFreeCommandBuffers(device, pool, 1, &scratch);
      fg->EndReallyZeroBatch(false);
      indirect = old_indirect;
      fills = discards = 0;
    }
'''
    retained = '' if layered else '''    else if (k == 3) REQUIRE(discards * 2 == cold);  // one pyramid and the old B flow
'''
    return code[:first]+'''  uint32_t cold = 0;
  for (int k = 0; k < 4; ++k) {
    fills = discards = 0;
    auto a = images[k == 3], b = images[k != 3];
    if (k == 3) b.sequence = 3;  // B of the first pair is A of the next
''' + abandoned + '''    const float phase = k == 3 ? 0.5f : 0.25f * (1 + k);
    REQUIRE(fg->Interpolate(cmd, k, a, b, phase, images[k + 2]) == zerofg::Status::kSuccess);
    if (k == 0) { cold = discards; REQUIRE(cold > 2); }
''' + retained + '''    else if (k < 3) REQUIRE(discards == 0);
  }
  barrier();
  for (int k = 0; k < 4; ++k) {
    copy.bufferOffset = (k + 2) * w * h * 4;
    const auto& out = images[k + 2];
    vkCmdCopyImageToBuffer(cmd, out.image, out.layout, buffer, 1, &copy);
  }
  barrier();
  const auto picture_fills = fills;
''' + code[end:]



def check_engines(folder, repo, *, layer_repair=False):
    """Run the pinned upstream fixture against this build's app library."""
    cache=(folder/'CMakeCache.txt').read_text()
    paths=dict(re.findall(r'^([A-Z_]+):(?:FILEPATH|PATH)=(.+)$',cache,re.M))
    fg=Path(paths['FG_DIR'])
    pin=json.loads(Path(__file__).with_name('zerofg.json').read_text())
    from export_zerofg import verify_tree
    verify_tree(fg,pin,patched=True,layer_repair=layer_repair)
    test='tools/df_check.cc'
    fixture=subprocess.check_output(
        ['git','--no-lazy-fetch','--no-replace-objects','-C',repo,'cat-file','blob',
         pin['directRgba8']+':'+test])
    if fixture!=(fg/test).read_bytes():
        raise ValueError('ZeroFG fixture and exported sources disagree')

    def adapt(code, old, new):
        if code.count(old)!=1: raise ValueError('Unexpected ZeroFG fixture: '+old)
        return code.replace(old,new)

    with tempfile.TemporaryDirectory(dir=folder) as tmp:
        src=Path(tmp)/'check.cc'
        for mode in ('ReallyZero','RC7','Batch','RC7Batch'):
            engine={'Batch':'ReallyZero','RC7Batch':'RC7'}.get(mode,mode)
            code=adapt(fixture.decode(),'info.vulkan =',f'info.mode = zerofg::Mode::k{engine}; info.vulkan =')
            if engine=='RC7':
                if mode=='RC7': code=rc7_driver_fixture(code,adapt)
                # The layered engine also dispatches render lists and clears
                # its own history. One render list may span the whole frame.
                code=adapt(code,'limit = Limit::Format;', '''grid = true;
  REQUIRE(resize(w, h) == zerofg::Status::kUnsupported);
  REQUIRE(bytes == start);
  grid = false;
  limit = Limit::Format;''')
                code=adapt(code,'indirect == (grid ? 0u : (hud ? 9u : 4u))','indirect > (hud ? 9u : 4u)')
                code=adapt(code,'picture_fills == (hud ? 3u : 1u)','picture_fills == (hud ? 8u : 6u)')
                code=adapt(code,'REQUIRE(fills == 1);','REQUIRE(fills == 6);')
            if mode=='Batch': code=cache_fixture(code,adapt)
            if mode.endswith('Batch'): code=batch_fixture(code,adapt,layered=engine=='RC7')
            src.write_text(code)
            binary=Path(tmp)/mode
            subprocess.run([paths['CMAKE_CXX_COMPILER'],'-std=c++17','-O2','-I',fg/'include',
                            '-I',paths['ZEROFG_VULKAN_HEADERS_DIR'],src,folder/'zerofg/libzerofg.a',
                            '-lvulkan','-o',binary],check=True)
            cases=[(mode,[]),(mode+'-HUD',['--hud'])]
            if mode=='ReallyZero':
                cases.extend([('DenseFlowSource',['--source']),('Split',['--split'])])
            if mode=='Batch':
                cases=[(mode,[]), ('BatchBlit',['--blit']), ('BatchCrop',['--crop'])]
            if mode=='RC7Batch':
                cases=[('RC7BatchBlit',['--blit']), ('RC7BatchPacked',['--packed']), ('RC7BatchCrop',['--crop'])]
            for name,flags in cases:
                for backend in ('Auto','Compat'):
                    output=folder/f'{name}-{backend}.bin'
                    args=flags+(['--compat'] if backend=='Compat' else [])
                    grid=output.with_suffix('.grid.bin')
                    if run(binary,[output,*args],0,validation=True) is None:
                        # A skipped driver must not inherit a prior driver's results.
                        output.unlink(missing_ok=True)
                        grid.unlink(missing_ok=True)
                        continue
                    if mode=='ReallyZero':
                        if run(binary,[grid,*args,'--grid'],0,validation=True) is None:
                            raise ValueError('Inconsistent split blit support on one device')
                        assert output.read_bytes()==grid.read_bytes(), f'cleanup mismatch: {output}'
                    if mode=='Batch':
                        retry=src.with_suffix('.retry.bin')
                        run(binary,[retry,*args,'--drop'],0,validation=True)
                        assert output.read_bytes()==retry.read_bytes(), f'abandoned buffer changed pixels: {output}'
                    print('PASS',output)


def verify(folder, grid15=False):
    probe=folder/'zerogpucheck'
    controls=folder/'probe_controls'
    for args,status in ((['--bad'],1),(['--turnip'],1),(['--grid-only']*2,1),
                        (['--turnip','/untrusted','libvulkan_freedreno.so','/untrusted'],5)):
        check(probe,args,status)
    for control,status in (('names',0),('guard',10),('fence',9),('timeout',2),('turnip-timeout',2),
                           ('dense',10),('sparse',10),('unwritten',11),('unchanged',11),('endpoint',14)):
        response=check(controls,[control],status)
        assert response['turnip']==int(control=='turnip-timeout')
    first=check(probe,['--grid-only'],0,validation=True)
    second=check(probe,[],0,validation=True)
    for report in (first,second):
        assert report['api']>=13 and not report['turnip'] and report['grid']==3
        assert report['samples']==32400 and 324<=report['changed']<=report['samples']
        assert report['ms']<=15000
    assert all(first[k]==0 for k in ['fg','backend','mid','left','right'])
    assert second['fg']==2 and second['backend'] in [1,2]
    assert second['mid']<min(second['left'],second['right'])
    direct=check(folder/'probe_direct',[],0,validation=True)
    assert direct['grid']==6 and direct['fg']==4
    if grid15:
        windows=check(folder/'probe_grid15',[],0,validation=True)
        assert windows['grid']==8 and windows['fg']==0


if __name__=='__main__':
    if not __debug__:
        raise SystemExit("Run without -O so all checks execute")
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--grid15',action='store_true',help='require the ZERO_TEST_GRID15 checks')
    parser.add_argument('--engines',type=Path,metavar='ZEROFG_REPO',
                        help='exercise both app modes, HUD and split pictures with the pinned upstream fixture')
    parser.add_argument('--layer-repair',action='store_true', help='require the opt-in export for --engines')
    parser.add_argument('build',type=Path,nargs='+')
    args=parser.parse_args()
    if args.layer_repair and not args.engines:
        parser.error('--layer-repair requires --engines')
    for build in args.build:
        verify(build.resolve(),args.grid15)
        if args.engines: check_engines(build.resolve(),args.engines,layer_repair=args.layer_repair)
    print('PASS: Vulkan synchronization, content, memory guards, errors and timeout')
