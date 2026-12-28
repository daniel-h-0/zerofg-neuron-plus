// Three matched foreground chains and two clean EV4 controls. Everything else
// uses an independently specified palette and geometry, frozen before scoring.
struct Case {
    std::string name;
    int factor, pair, scene=-1, variant=0;
    bool next() const {return scene>=0 && pair>0;}
    bool matched() const {return scene>=0;}
};
std::array<Frame,14> source;
uint32_t rgb(int r,int g,int b){return uint32_t(r)|(uint32_t(g)<<8)|(uint32_t(b)<<16)|0xff000000u;}
int channel(uint32_t c,int k){return (c>>(8*k))&255;}
void load(){
    std::string path="clip-"+std::to_string(H)+".gz";
    gzFile input=gzopen(path.c_str(),"rb");
    MUST(input);
    std::vector<uint8_t> bytes(PIX*3);
    for(auto &f:source){
        f.resize(PIX);
        MUST(gzread(input,bytes.data(),int(bytes.size()))==int(bytes.size()));
        for(int i=0;i<int(PIX);++i)f[i]=rgb(bytes[3*i],bytes[3*i+1],bytes[3*i+2]);
    }
    MUST(gzgetc(input)==-1 && gzeof(input) && gzclose(input)==Z_OK);
}
std::vector<Case> cases(){
    std::vector<Case> v;
    for(auto c:{Case{"town_clean",2,0,0},Case{"forest_clean",2,0,1},
            Case{"town_slats",2,0,0},Case{"town_blind",2,0,0,1},Case{"forest_slats",2,0,1,1}}){
        for(c.pair=0;c.pair<3;++c.pair)v.push_back(c);
    }
    for(auto n:{"reed", "rising", "reverse", "same-ink", "cross-ink", "soft", "screen", "pan"}){
        for(int gap=2;gap<=4;++gap)v.push_back({n,gap,0});
    }
    for(auto n:{"edge", "stopped", "flash", "arrive", "blink", "cut", "repaint",
                 "single-ink", "fast", "dim", "micro", "tiny", "opposed", "same-split"}){
        v.push_back({n,4,0});
    }
    return v;
}
int floordiv(int v,int n){return v/n-(v%n<0);}
struct Image {Frame pixel;std::vector<uint8_t> owner;};
using Region=std::vector<uint8_t>;
Image picture(const Case& c,int phase){
    const int w=W,h=H,n=c.factor;
    MUST(phase>=0 && phase<=n);
    Image f{Frame(PIX),Region(PIX)};
    auto& out=f.pixel;
    auto& z=f.owner;
    const auto &name=c.name;
    const int dir=1-2*c.variant;
    if(c.matched()){
        const int tick=2*c.pair+phase-2;
        out=source[7*c.scene+2*c.pair+phase];
        if(name.find("clean")!=std::string::npos)return f;
        const int width=w/4,height=2*h/3;
        const int left=w/2+dir*(w/10+floordiv(6*tick,n))-width/2;
        const int top=h/6+floordiv((c.variant?3:-2)*tick,n);
        for(int v=0;v<height;++v)for(int u=0;u<width;++u){
            const int p=(v+top)*w+u+left;
            int stripe=(u+v/28)%18;
            if(stripe>=6 && v%119>=8){z[p]=1;continue;}
            int tone=stripe<3?56:208;
            out[p]=rgb(tone,tone+13,tone+26);
            z[p]=2;
        }
        if(name=="town_blind" && tick>0)return f;
        const int lx=w/2+dir*w/10-115,ty=5*h/9;
        for(int y=0;y<65;++y)for(int x=0;x<230;++x){
            const int p=(ty+y)*w+x+lx;
            const bool ink=(x/4%3==1 && y/6%4<=2) || (x+3*y)%51<2;
            int a=ink?8:5;
            auto value=[&](int k){
                return (a*(ink?220-20*k:31+23*k)+(8-a)*channel(out[p],k)+4)/8;
            };
            out[p]=rgb(value(0),value(1),value(2));z[p]=6;
        }
        return f;
    }
    auto pos=[&](int v){return floordiv(v*phase,n);};
    const int travel=pos(13),rise=pos(-7);
    const Frame& texture=source[(name=="cut" && phase==n)?9:2];
    for(int y=0;y<h;++y)for(int x=0;x<w;++x){
        int sx=(x+w+travel)%w,sy=(y+h+rise)%h;
        out[y*w+x]=texture[sy*w+sx];
    }
    if(name=="pan" || (name=="flash" && phase>0) || (name=="cut" && phase==n) || (name=="arrive" && phase<n))return f;
    int dx=9,dy=-5;
    if(name=="rising"){dx=-4;dy=-13;}
    if(name=="reverse"){dx=-15;dy=7;}
    if(name=="fast"){dx=25;dy=-29;}
    if(name=="stopped" || name=="blink"){dx=dy=0;}
    if(name=="micro"){dx=1;dy=1;}
    const int width=name=="tiny"?40:3*w/10,height=7*h/12;
    const int x0=name=="edge"?-24:13*w/40+7;
    const int y0=3*h/16+9;
    const int left=x0+pos(dx),top=y0+pos(dy);
    uint32_t cool=rgb(37,67,141),warm=rgb(246,182,36);
    if(name=="blink" && phase==n)std::swap(cool,warm);
    if(name=="single-ink")warm=cool;
    if(name=="dim")warm=rgb(61,78,152);
    if(name=="repaint" && phase==n){cool=rgb(32,71,113);warm=rgb(231,186,45);}
    const bool soft=name=="soft", opposed=name=="opposed",split=name=="same-split";
    for(int v=0;v<height;++v)for(int u=0;u<width;++u){
        int stripe=(u+2*(v/31)+7)%23;
        bool primary=u<width/2 || (!opposed && !split);
        int x=primary?left+u:x0+u+pos(-dx);
        int y=primary?top+v:y0+v+pos(split?dy:-dy);
        if(x<0 || x>=w || y<0 || y>=h)continue;
        int p=y*w+x;
        if(stripe>=8 && v%83>=9)continue;
        uint32_t color=stripe<4?cool:warm;
        if(soft){
            auto mix=[&](int k){return (5*channel(out[p],k)+11*channel(color,k)+8)/16;};
            out[p]=rgb(mix(0),mix(1),mix(2));z[p]=3;
        }else{out[p]=color;z[p]=primary?2:4;}
    }
    const bool collision=name=="same-ink" || name=="cross-ink";
    if(collision || name=="screen"){
        for(int j=0;j<83;++j)for(int i=0;i<109;++i){
            if(i%11<4 && j%13>=5)continue;
            int x=x0+width/2+i-56,y=y0+height/2+j-49;
            if(name=="cross-ink"){x+=pos(-11);y+=pos(14);}
            int p=y*w+x;
            out[p]=collision?(i%7<3?cool:warm):(i%7<3?rgb(20,11,3):rgb(237,226,243));z[p]=6;
        }
    }
    return f;
}
