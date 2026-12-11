// Search rounded / sweep / finite-pass conventions for anchor TV at tau=2,D1.
#include <bits/stdc++.h>
using namespace std;
static double rnd(double x,int mode){
  if(mode==0) return round(x);
  if(mode==1) return floor(x);
  return trunc(x);
}
int main(){
  const int N=8;
  const double D[N]={1000,0,1000,0,0,0,0,0};
  const double TV[4]={250,750,250,750};
  const int KEY[4]={0,2,4,6};
  vector<double> C={0,0.25,0.5,0.75,1,-0.25,-0.5,-0.75,-1,2.0/3,-1.0/3,1.0/3};
  long hits=0;
  // Model A: table-domain Jacobi sweeps of y[k]=a*d[k]+b*d[k-q]+r*y[k-q],
  // with optional rounding of y each sweep; report each sweep's even keys.
  for(int q=1;q<=8;q++)
  for(double a:C)for(double b:C)for(double r:C)
  for(int rm=0;rm<3;rm++)
  for(int iters=1;iters<=64;iters++){
    double y[8]={0,0,0,0,0,0,0,0};
    for(int it=0;it<iters;it++){
      double yn[8];
      for(int k=0;k<N;k++){
        int kq=(k-q+N)%N;
        double v=a*D[k]+b*D[kq]+r*y[kq];
        yn[k]= rm==0 ? v : rnd(v,rm);
      }
      memcpy(y,yn,sizeof y);
    }
    bool ok=true;
    for(int i=0;i<4;i++) if(fabs(y[KEY[i]]-TV[i])>1e-6){ok=false;break;}
    if(ok){
      cout<<"SWEEP HIT q="<<q<<" a="<<a<<" b="<<b<<" r="<<r<<" rm="<<rm
          <<" iters="<<iters<<" y=";
      for(double v:y) cout<<fixed<<setprecision(2)<<v<<",";
      cout<<"\n"; if(++hits>30) return 0;
    }
  }
  cerr<<"sweep search done hits="<<hits<<"\n";
  return 0;
}
