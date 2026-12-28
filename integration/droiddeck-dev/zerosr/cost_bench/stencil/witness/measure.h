struct Scores {
    long long rgb=0,squared=0,severe=0,lonely=0,worst=0,vertical=0,horizontal=0,temporal=0;
};

struct Evidence {
    uint32_t left,right,a,b,target;
    Scores control,trial;
    long long changed=0,better=0,worse=0,fixed=0,added=0;
    long long worst_gain=0,worst_loss=0;
};

struct History {
    Frame control,trial;
    int truth=-1;
};

int channel(uint32_t pixel,int index){
    return (pixel>>(8*index))&255;
}

int luma(uint32_t pixel){
    return (77*channel(pixel,0)+150*channel(pixel,1)+29*channel(pixel,2)+128)>>8;
}

struct Scan {
    static constexpr int columns=(W+31)/32,rows=(H+31)/32;
    std::array<int,columns*rows> tiles{};
    std::vector<uint8_t> bad=std::vector<uint8_t>((W+2)*(H+2));
    void finish(Scores& score)const{
        score.worst=*std::max_element(tiles.begin(),tiles.end());
        for(int y=1;y<=int(H);++y)for(int x=1;x<=int(W);++x){
            int i=y*(W+2)+x;
            if(!bad[i])continue;
            int n=0;
            for(int r=-1;r<=1;++r)for(int c=-1;c<=1;++c)n+=bad[i+r*int(W+2)+c];
            score.lonely+=n==1;
        }
    }
};

Evidence score(const Frame& x,const Frame& y,const Clip& clip,int start,int factor,int phase,History& history){
    const Frame& truth=clip[start+phase];
    Evidence e{};
    e.left=crc(x);e.right=crc(y);e.target=crc(truth);
    e.a=crc(clip[start]);e.b=crc(clip[start+factor]);
    Scan sa,sb;
    std::array<int,W> up_a{},up_b{};
    for(int row=0;row<int(H);++row){
        int left_a=0,left_b=0;
        for(int col=0;col<int(W);++col){
            int at=row*W+col;
            MUST((x[at]>>24)==255 && (y[at]>>24)==255);
            int a=0,b=0,m=0,n=0;
            for(int channel_index=0;channel_index<3;++channel_index){
                int target=channel(truth[at],channel_index);
                int dx=channel(x[at],channel_index)-target,dy=channel(y[at],channel_index)-target;
                a+=std::abs(dx);b+=std::abs(dy);
                e.control.squared+=dx*dx;e.trial.squared+=dy*dy;
                m=std::max(m,std::abs(dx));n=std::max(n,std::abs(dy));
                if(history.truth>=0){
                    int reference=channel(clip[history.truth][at],channel_index);
                    e.control.temporal+=std::abs(dx-(channel(history.control[at],channel_index)-reference));
                    e.trial.temporal+=std::abs(dy-(channel(history.trial[at],channel_index)-reference));
                }
            }
            e.changed+=x[at]!=y[at];e.better+=b<a;e.worse+=b>a;
            e.control.rgb+=a;e.trial.rgb+=b;
            int tile=(row/32)*Scan::columns+col/32;
            sa.tiles[tile]+=a;sb.tiles[tile]+=b;
            int local=(row+1)*(W+2)+col+1;
            if(m>=64){sa.bad[local]=1;e.control.severe++;}
            if(n>=64){sb.bad[local]=1;e.trial.severe++;}
            e.fixed+=m>=64 && n<64;e.added+=m<64 && n>=64;
            int ref=luma(truth[at]),ra=luma(x[at])-ref,rb=luma(y[at])-ref;
            auto square=[](int v){return v*v;};
            if(col){e.control.horizontal+=square(ra-left_a);e.trial.horizontal+=square(rb-left_b);}
            if(row){e.control.vertical+=square(ra-up_a[col]);e.trial.vertical+=square(rb-up_b[col]);}
            left_a=up_a[col]=ra;left_b=up_b[col]=rb;
        }
    }
    sa.finish(e.control);sb.finish(e.trial);
    for(size_t i=0;i<sa.tiles.size();++i){
        const long long delta=sb.tiles[i]-sa.tiles[i];
        e.worst_gain=std::max(e.worst_gain,-delta);
        e.worst_loss=std::max(e.worst_loss,delta);
    }
    history.control=x;history.trial=y;history.truth=start+phase;
    return e;
}
