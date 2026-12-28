    load();
    const auto suite=cases();
    for(int round=0;round<rounds;++round){
        uint32_t previous=0;
        int id=0;
        for(const auto& v:suite){
            const auto& clip=clips[v.clip];
            const auto& a=clip.frames[v.begin];
            const auto& b=clip.frames[v.begin+v.gap];
            if(v.reset())reset(engines);
            else MUST(crc(a)==previous);
            previous=crc(b);
            compare(engines,id,round,v.begin/v.gap,v.begin,v.factor,a,b,v.broken);
            ++id;
            std::fflush(stdout);
        }
    }
