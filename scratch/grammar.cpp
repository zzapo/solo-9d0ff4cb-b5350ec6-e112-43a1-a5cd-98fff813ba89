// Fast synthesis search for a simple beat convention producing the anchor TV.
#include <bits/stdc++.h>
using namespace std;
int main() {
    const int N=8;
    const double D[N]={1000,0,1000,0,0,0,0,0};
    const double TV[4]={250,750,250,750};
    const int KEY[4]={0,2,4,6};
    vector<double> C={0,0.25,0.5,0.75,1.0,-0.25,-0.5,-0.75,-1.0,2.0/3,-1.0/3,1.0/3,1.5,-1.5};
    int hits=0;
    double s[8],y[8];
    for(int q=1;q<=8;q++)
    for(double c0:C)for(double c1:C)for(double c3:C)
    for(double g0:C)for(double g1:C)for(double g3:C){
        for(int k=0;k<N;k++){
            double dq=(k-q>=0)?D[k-q]:0.0;
            double sq=(k-q>=0)?s[k-q]:0.0;
            s[k]=g0*D[k]+g1*dq+g3*sq;
            y[k]=c0*D[k]+c1*dq+c3*sq;
        }
        bool ok=true;
        for(int i=0;i<4;i++) if(fabs(y[KEY[i]]-TV[i])>1e-6){ok=false;break;}
        if(ok){
            cout<<"HIT1 q="<<q<<" c=("<<c0<<","<<c1<<","<<c3<<") g=("<<g0<<","<<g1<<","<<g3<<") y=";
            for(double v:y) cout<<fixed<<setprecision(2)<<v<<",";
            cout<<"\n"; hits++;
            if(hits>40) return 0;
        }
    }
    cerr<<"one-pass hits "<<hits<<"\n";
    return 0;
}
