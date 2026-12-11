// Search integer canonical wave causal traces for the TV quadruple anywhere.
#include <bits/stdc++.h>
using namespace std;
int main(){
  const int N=8;
  const long long D[N]={1000,0,1000,0,0,0,0,0};
  const long long TV[4]={250,750,250,750};
  int hits=0;
  for(int q=1;q<=12;q++)
  for(int mode=0;mode<3;mode++){ // 0 trunc  1 round  2 floor
    int H=512;
    vector<long long> u(H+q+4,0), y(H,0);
    auto qdiv=[&](long long num,long long den)->long long{
      if(mode==0) return num/den;                 // C++ trunc
      if(mode==1) return llround((long double)num/(long double)den);
      if(mode==2) return (long long)floor((long double)num/(long double)den);
      return 0;
    };
    for(int t=0;t<H;t++){
      long long d=D[t%N];
      long long e=(t-q>=0)?u[t-q]:0;
      long long V=qdiv(2*(d+e),3);
      y[t]=V;
      u[t]=V-e;
    }
    for(int a=0;a+6<H;a++){
      long long sub[4]={y[a],y[a+2],y[a+4],y[a+6]};
      for(int rot=0;rot<4;rot++){
        bool ok=true;
        for(int i=0;i<4;i++) if(sub[(i+rot)%4]!=TV[i]){ok=false;break;}
        if(ok){
          cout<<"HIT q="<<q<<" mode="<<mode<<" start="<<a<<" rot="<<rot<<"\n";
          hits++; if(hits>20) return 0;
        }
      }
    }
  }
  cerr<<"integer trace search hits="<<hits<<"\n";
}
