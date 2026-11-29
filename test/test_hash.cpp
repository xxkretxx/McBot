#include "../src/mc/crypto.h"
#include <cstdio>
int main(){ const char* n[]={"Notch","jeb_","simon"}; for(auto s:n) printf("%s %s\n",s,minecraftServerHash(s,nullptr,0,nullptr,0).c_str()); }
