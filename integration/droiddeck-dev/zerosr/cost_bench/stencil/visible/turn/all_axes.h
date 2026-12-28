// Full three-axis version for the signed procedural and captured-texture
// controls. The zero-pitch case uses the existing exact reference.
#pragma once
#include "fixed_axis.h"

struct PathAxis {
    FixedAxis level;
    const bool pitched;
    const bool inside;
    double matrix[3][3]{};
    PathAxis(float time,int shift,int roll,int width,float focal,int seed)
        : level(time,shift,roll,width,focal), pitched(seed%5!=2), inside(level.inside) {
        if (!inside || !pitched) return;
        const double yaw=std::atan(shift*.5/focal), spin=roll*(.5/width), pitch=.0005*(seed%5-2);
        // The source applies Rx(-pitch) Ry(yaw) Rz(spin) to each ray.
        const double y=std::sin(yaw), v=std::cos(yaw), r=std::sin(spin), u=std::cos(spin);
        const double p=std::sin(pitch), w=std::cos(pitch);
        const double a[3][3]={{v*u,v*r,-y},{-w*r-p*y*u,w*u-p*y*r,-p*v},
                              {-p*r+w*y*u,p*u+w*y*r,w*v}};
        const double b[3][3]={{v*u,-v*r,y},{w*r-p*y*u,w*u+p*y*r,p*v},
                              {-p*r-w*y*u,-p*u+w*y*r,w*v}};
        double d[3][3]{};
        for(int j=0;j<3;++j)for(int k=0;k<3;++k)for(int i=0;i<3;++i)d[j][k]+=a[i][j]*b[i][k];
        double axis[3]={d[2][1]-d[1][2],d[0][2]-d[2][0],d[1][0]-d[0][1]};
        const double norm=std::hypot(axis[0],axis[1],axis[2]);
        const double angle=(time+.5)*std::atan2(norm,d[0][0]+d[1][1]+d[2][2]-1);
        const double c=std::cos(angle), s=std::sin(angle);
        for(double& x:axis)x=norm?x/norm:0;
        // Rodrigues rotation around the relative rotation axis, in A's coordinates.
        for(int j=0;j<3;++j)for(int k=0;k<3;++k){
            const double skew=j==k?0:((j+1)%3==k?-1:1)*axis[3-j-k];
            const double value=(j==k?c:0)+(1-c)*axis[j]*axis[k]+s*skew;
            for(int i=0;i<3;++i)matrix[i][k]+=a[i][j]*value;
        }
    }
    void apply(float u,float v,float& x,float& y,float& z) const {
        if(!inside)return;
        if(!pitched){level.apply(u,v,x,y,z);return;}
        auto row=[&](int j){return float(matrix[j][0]*u+matrix[j][1]*v+matrix[j][2]);};
        x=row(0);y=row(1);z=row(2);
    }
};
