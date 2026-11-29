#include "../src/mc/inflate.h"
#include <zlib.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
int main(){
  srand(1); int fails=0;
  for(int t=0;t<3000;t++){
    size_t n = rand()% (t<2000? 3000 : 200000);
    std::vector<uint8_t> src(n);
    int mode=t%4;
    for(size_t i=0;i<n;i++) src[i]= mode==0? rand(): mode==1? (rand()%4): mode==2? "abcabcxyz"[i%9] : (i/37)%256;
    uLongf cl=compressBound(n); std::vector<uint8_t> c(cl);
    compress2(c.data(),&cl,src.data(),n,t%10); c.resize(cl);
    std::vector<uint8_t> out(n+1);
    int r=zlibInflate(c.data(),c.size(),out.data(),n);
    if(r!=(int)n || memcmp(out.data(),src.data(),n)){fails++; printf("fail t=%d n=%zu r=%d\n",t,n,r);}
    // prefix decode
    if(n>10){ uint8_t pre[8]; int r2=zlibInflate(c.data(),c.size(),pre,8); if(r2!=8||memcmp(pre,src.data(),8)){fails++;printf("prefix fail\n");}}
    // stored roundtrip
    std::vector<uint8_t> st; zlibStore(src.data(),n,st);
    std::vector<uint8_t> o2(n+1); uLongf ol=n+1; int zr=uncompress(o2.data(),&ol,st.data(),st.size());
    if(zr!=Z_OK||ol!=n||memcmp(o2.data(),src.data(),n)){fails++;printf("store fail %d\n",zr);}
  }
  printf("fails=%d\n",fails); return fails!=0;
}
