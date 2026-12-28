        // One trial per compile. Leave motion, the HUD decision and cleanup unchanged.
        vec2 bound = vec2(float(W-1),float(H-1));
        vec2 dA=min(pa,bound-pa), dB=min(pb,bound-pb);
        float insideA=min(dA.x,dA.y), insideB=min(dB.x,dB.y);
        bool needB=insideA < -2.0 && insideB >= 1.0;
        bool needA=insideB < -2.0 && insideA >= 1.0;
        if ((needA || needB) && dis>8.0 && hud_l1(centerA,centerB)>0.05) {
          bool adopt=true;
#if RIM_MODE>=2
          // From the in-frame origin on the clipped side, check a full step
          // to the opposite endpoint and the flow back to that origin.
          vec2 vel=pb-pa, origin=vec2(px,py);
          vec2 step=needB?vel:-vel, goal=origin+step;
          vec2 support=needB?motionA:motionB;
          vec2 margin=min(goal,bound-goal);
          int target=needB?1:0;
          adopt=min(margin.x,margin.y)>=1. && length(step)>12.;
          if (adopt) {
            vec2 inverse=full_flow_t(target,sc,goal.x,goal.y);
            vec3 l=needB?centerA:centerB;
            vec3 right=real_bil(target,goal.x,goal.y);
            float local=hud_l1(l,right), still=hud_l1(centerA,centerB);
            adopt=local<0.065 && local<0.67*still && length(inverse+step)<=max(3.5,0.08*length(step)) &&
                  length(support-step)<=max(3.5,0.08*length(step));
          }
#endif
#if RIM_MODE==3
          // A four-tap color veto for mixed or textured visible surfaces.
          if (adopt) {
            vec2 visible=needB?pb:pa;
            vec3 value=needB?cb:ca;
            float rough=0.0;
            for (int i=0;i<4;i++) {
              vec2 offset=i==0?vec2(-4.,-3.):i==1?vec2(4.,3.):i==2?vec2(3.,-4.):vec2(-3.,4.);
              vec2 tap=visible+offset;
              rough=max(rough,hud_l1(value,real_bil(target,tap.x,tap.y)));
            }
            adopt=rough<.050;
          }
#endif
#if RIM_MODE==5
          if(adopt) {
            // Both origin neighborhoods need discriminating evidence.
            vec2 edge=vec2(0.0);
            for(int k=0;k<4;k++) {
              ivec2 delta=k==0?ivec2(4,0):k==1?ivec2(-4,0):k==2?ivec2(0,4):ivec2(0,-4);
              ivec2 q=clamp(ivec2(x,y)+delta,ivec2(0),ivec2(W-1,H-1));
              edge.x=max(edge.x,hud_l1(centerA,texelFetch(realA,q,0).rgb));
              edge.y=max(edge.y,hud_l1(centerB,texelFetch(realB,q,0).rgb));
            }
            adopt=min(edge.x,edge.y)>=.05;
          }
#endif
          if(adopt) {
#if RIM_MODE<3
            if(needB)ca=cb;
            else cb=ca;
#else
            vec3 diff=abs(ca-cb);
#if RIM_MODE>=4
            // Bound the per-channel shift of the clipped color. A zero
            // difference leaves the output alone and cannot divide by zero.
            float peak=max(diff.r,max(diff.g,diff.b));
            float gain=min(.70, .06/max(peak,.01));
#else
            float gain=1.0;
#endif
            if(needB)ca=mix(ca,cb,gain);
            else cb=mix(cb,ca,gain);
#endif
          }
        }
