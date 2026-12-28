// Host diagnostic, compiled into each comparison arm. Neither the target
// image nor any label is available here. Sample the highest-gradient 4x4
// cell of every 8x8 cell under a proposed silhouette and its camera halo.
#pragma once
namespace {
template<class T>
auto recheck(const T& model,const Work& w,const Foreground& f,const Plan& p,int x,int y,int)
    ->decltype(model.confirm_edge(w.job,p,f,x,y)){
    return model.confirm_edge(w.job,p,f,x,y);
}
inline bool recheck(const Project&,const Work&,const Foreground&,const Plan&,int,int,...){return false;}

void landings(std::FILE* trace,const char* clip,const char* arm,const Work& w,
              const uint8_t* base,const uint8_t* unmasked){
    // A rejected proposal has no initialized tile flags or fitted vectors.
    const bool declined=!w.fg;
    const auto& f=*(declined?rejected(w,0):w.fg);
    const auto& j=w.job;
    const auto& grid=j.s->g[j.src&1];
    Project masked{w.camera,w.overlay,nullptr,projection_mask(w,0)},plain{w.camera,w.overlay};
    for(int ty=0;ty<ny;ty++)for(int tx=0;tx<nx;tx++){
        if(!declined && !f.tile_fg[ty][tx] && !f.tile_halo[ty][tx]){
            // A donor offset can reach a silhouette from outside its
            // estimated halo. Include any such changed tile on this arm.
            bool extra=false;
            if(unmasked)for(int slot=0;slot<w.count && !extra;slot++){
                for(int y=32*ty;y<low(H,32*ty+32);y++){
                    int off=slot*bytes+y*pitch+tx*128;
                    if(std::memcmp(base+off,unmasked+off,128)){extra=true;break;}
                }
            }
            if(!extra)continue;
        }
        bool local=!w.projected && w.needs_plans();
        const auto p=local?w.plans->p[ty][tx]:Plan{};
        auto vote=[&](const Project& model){
            return w.projected?1:local?int(model.use(j,p,tx*32,ty*32)):-1;
        };
        int use=vote(masked),ordinary=vote(plain);
        if(declined){
            if(local && !use && recheck(plain,w,f,p,tx*32,ty*32,0))use=1;
            bool direct=false;
            for(int v=4*ty;v<low(eh,4*ty+4);v++)for(int u=4*tx;u<4*tx+4;u++)
                direct|=f.mask[v][u]!=0;
            if(!direct && use==ordinary)continue;
        }
        int vx=declined?0:f.vx16[ty][tx],vy=declined?0:f.vy16[ty][tx];
        int dx=rnd(vx,16),dy=rnd(vy,16);
        for(int v=4*ty;v<low(eh,4*ty+4);v++)for(int u=4*tx;u<4*tx+4;u++){
            int x=8*u+2,y=8*v+2,gradient=-1;
            for(int k=0;k<4;k++){
                int a=u*2+(k&1),b=v*2+(k>>1);
                if(a<1 || b<1 || a>=qw-1 || b>=qh-1)continue;
                int g=diff(grid.row(b)[a+1],grid.row(b)[a-1])+
                      diff(grid.row(b+1)[a],grid.row(b-1)[a]);
                if(g>gradient){gradient=g;x=4*a+2;y=4*b+2;}
            }
            auto error=[&](bool reverse,int a,int b){
                if(unsigned(x+a)>=W || unsigned(y+b)>=H)return -1;
                auto left=(reverse?j.b:j.a)+4*x+pitch*y;
                auto right=(reverse?j.a:j.b)+4*(x+a)+pitch*(y+b);
                return diff(left[0],right[0])+diff(left[1],right[1])+diff(left[2],right[2]);
            };
            Project::Step at{View::coord(x-W/2),View::coord(y-H/2),w.camera.model};
            auto a=at.tap(0,1.f),b=at.tap(0,-1.f);
            int ax=a.x+(a.fx>=8),ay=a.y+(a.fy>=8),bx=b.x+(b.fx>=8),by=b.y+(b.fy>=8);
            auto corner=[&](bool back){
                int sx=(back?f.bwd_x:f.fwd_x)[ty][tx],sy=(back?f.bwd_y:f.fwd_y)[ty][tx];
                return error(back,(sx+1)>>1,(sy+1)>>1);
            };
            std::fprintf(trace,"%s,%s,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,"
                               "%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d\n",
                clip,arm,H,w.count+1,(w.count+1)*j.src,x,y,gradient,f.comp[v][u],f.mask[v][u],
                int(w.projected),use,ordinary,vx,vy,ax,ay,bx,by,p.main.x,p.main.y,
                error(false,0,0),declined?-1:error(false,dx,dy),declined?-1:error(true,-dx,-dy),
                error(false,ax,ay),error(true,bx,by),corner(false),corner(true),
                local?error(false,p.main.x,p.main.y):-1,local?error(true,-p.main.x,-p.main.y):-1,
                int(w.overlay!=nullptr),int(declined),int(w.fg && !projection_mask(w,0)),
                int(w.projected && exposure(f,0)),w.overlay?int(w.overlay->region(x,y,true)):0,
                p.second.x,p.second.y,local?error(false,p.second.x,p.second.y):-1,
                local?error(true,-p.second.x,-p.second.y):-1);
        }
    }
}
} // namespace
