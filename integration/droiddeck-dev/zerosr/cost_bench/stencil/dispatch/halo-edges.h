    auto chart=[](unsigned tick, unsigned test){
        Frame result(PIX);
        for(uint32_t y=0;y<H;y++)for(uint32_t x=0;x<W;x++){
            const uint32_t X=x+tick*3,Y=y+tick*5;
            uint32_t color=0xff000000 | (((X+Y+((X^Y)*2312))*7453)&0xffffff);
            bool h=x+test%8>=W || y+test%7>=H || x<test%5 || y<test%4;
            if((h && tick%2)|| (test%3==0 && x>W-18 && y<14))color=0xf213a6ffu;
            result[y*W+x]=color;
        }
        return result;
    };
    for(int r=0;r<rounds;r++)for(int i=0;i<18;i++){
        if(i%3==0)reset(engines);
        const int n=2+(i/3)%3, pair=i%3;
        compare(engines,i,r,pair,pair*n,n,chart(pair*n,i/3),chart((pair+1)*n,i/3));
    }
