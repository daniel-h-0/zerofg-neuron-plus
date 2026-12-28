"""Host-only non-origin crop and optional halo controls."""
from quiet_probe import change


def exercise(kit, tree, base, halo, test):
    if halo:
        context = tree / 'src/df/dispatch/df_context.cc'
        context.write_text(change(context.read_text(), '#define ZFG_DF_PRODUCT_DROP 512 ',
                                  '#define ZFG_DF_PRODUCT_DROP 0 '))
    main = kit / 'kit.cc'
    source = change(main.read_text(), 'bool rc7,trace,', '''const bool reject=std::getenv("BAD_CROP")!=nullptr;
const bool cropped=reject || std::getenv("PACKED_CROP")!=nullptr;
bool rc7,trace,''')
    source = change(source, 'a.format=packed && i>=2?', '''if(i<2 && cropped){
            a.width+=2;a.height+=2;
            a.active_rect={1,1,W,H};
        }
        a.format=cropped && !reject && i<2?''')
    source = change(source, 'create.extent={W,H,1};', 'create.extent={a.width,a.height,1};')
    source = change(source, '        vkCmdCopyBufferToImage(cmd,staging,',
                    '        if(cropped)region.imageOffset={1,1,0};\n        vkCmdCopyBufferToImage(cmd,staging,')
    source = change(source, 'images[i].im.layout,1,&region);',
                    'images[i].im.layout,1,&region);\n        region.imageOffset={0,0,0};')
    main.write_text(source)
    cases = kit / 'reload-cases.h'
    built = 14 if base else 12 + int(halo)
    add_crop = int(not base)
    binds = 8 if base or halo else 6
    text = change(cases.read_text(), test, f'''        MUST(out.call==uint32_t({binds}*(factor-1)+2+4*int(cropped)));
''')
    text = change(text, '        auto out=run(fg.get(),factor,false,false,false);', f'''        MUST(cost.built==uint32_t({built}+{add_crop}*int(cropped && !reject)));
        if(reject){{
            begin();
            updates=writes=0;
            fg->BeginReallyZeroBatch();
            MUST(fg->Interpolate(cmd,0,images[0].im,images[1].im,0.5f,images[2].im)==zerofg::Status::kUnsupported);
            MUST(!updates && !writes);
            OK(vkEndCommandBuffer(cmd));
            OK(vkResetCommandPool(device,pool,0));
            fg->EndReallyZeroBatch(false);
            std::printf("unsupported\\n");
            break;
        }}
        auto out=run(fg.get(),factor,false,false,false);''')
    cases.write_text(text)
