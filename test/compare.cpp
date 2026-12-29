#include "ref.h"
extern "C" {
#include "../app/dsp/upd933.h"
}
#include "../app/dsp/cz_tables.h"
#include <cstdio>
#include <cstdlib>
int main(){
    for(uint32_t d=1; d<=2048; d++) for(uint32_t x=0; x<2*d; x++){
        uint32_t q=(x*CZ_RECIP[d])>>20; if(q*d>(x<<10)) q--;
        if(q!=x*1024u/d){ printf("deling fout %u/%u\n",x,d); return 1; } }
    printf("deling exact voor alle d=1..2048\n");
    long total=0; long nonzero=0;
    for(int seed=1; seed<=2000; seed++){
        srand(seed); upd933_device a; static upd933_t b; upd933_init(&b); g_lfsr=0xACE1;
        auto wr=[&](int r,int v){ a.reg(r,v); upd933_write(&b,r,v); };
        for(int n=0;n<8;n++){ wr(0x68+n, rand()&0xffff); wr(0x60+n, rand()%0xE201); }
        for(int i=0;i<4000;i++){
            if(i%50==0) for(int k=0;k<6;k++){
                static const int base[]={0x00,0x10,0x20,0x60,0x68,0x98,0xB8};
                int t=base[rand()%7], n=rand()%(t==0xB8?4:8);
                wr(t+n, rand()&0xffff);
            }
            int x=a.render(), y=upd933_render(&b); total++; nonzero+=x!=0;
            uint32_t q=0; for(int n=0;n<8;n++) q|=(a.m_dca[n].m_irq<<n)|(a.m_dcw[n].m_irq<<(8+n))|(a.m_dco[n].m_irq<<(16+n));
            if(q!=b.irq){ printf("IRQ-VERSCHIL seed %d sample %d\n",seed,i); return 1; }
            if(x!=y){ printf("VERSCHIL seed %d sample %d: %d vs %d\n",seed,i,x,y); return 1; }
        }
    }
    printf("identiek (audio + IRQ-vlaggen): %ld samples (%ld niet-nul)\n", total, nonzero);
}
