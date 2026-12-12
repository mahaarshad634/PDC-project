#include "common.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <mutex>
#include <random>
#include <thread>
#include <vector>

struct Stats { long n=0, alerts=0; double sum=0, rain=0, maxT=-1e9, minT=1e9; };
struct Result { Stats c[3]; };

void process(const std::vector<Reading>& v,size_t from,size_t to,Result& out){
    Result res;                       // local: no lock needed
    for(size_t i=from;i<to;i++){
        const Reading& r=v[i]; Stats& s=res.c[r.city];
        s.n++; s.sum+=r.temp; s.rain+=r.rain;
        s.maxT=std::max(s.maxT,r.temp); s.minT=std::min(s.minT,r.temp);
        s.alerts+=(r.temp>40)+(r.temp<2)+(r.rain>20)+(r.wind>60)+(r.hum>90)+(r.vis<200);
    }
    out=res;
}

Result parallel(const std::vector<Reading>& v,int T){
    std::vector<Result> part(T); std::vector<std::thread> th;
    for(int t=0;t<T;t++)
        th.emplace_back(process,std::cref(v),v.size()*t/T,v.size()*(t+1)/T,std::ref(part[t]));
    for(auto& x:th) x.join();
    Result total;
    for(auto& p:part) for(int c=0;c<3;c++){
        Stats& a=total.c[c]; const Stats& b=p.c[c];
        a.n+=b.n; a.alerts+=b.alerts; a.sum+=b.sum; a.rain+=b.rain;
        a.maxT=std::max(a.maxT,b.maxT); a.minT=std::min(a.minT,b.minT);
    }
    return total;
}

bool same(const Result& a,const Result& b){
    for(int c=0;c<3;c++){
        const Stats &x=a.c[c], &y=b.c[c];
        if(x.n!=y.n||x.alerts!=y.alerts||x.maxT!=y.maxT||x.minT!=y.minT) return false;
        if(std::fabs(x.sum-y.sum)>1e-4||std::fabs(x.rain-y.rain)>1e-4) return false;
    }
    return true;
}

template<class F> double timeMs(F f){
    auto a=std::chrono::steady_clock::now(); f();
    return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-a).count();
}

void race(){
    const long EACH=5000000; std::mutex m;
    for(int mode=0;mode<3;mode++){
        volatile long shared=0; std::vector<long> local(4,0); std::vector<std::thread> th;
        double ms=timeMs([&]{
            for(int t=0;t<4;t++) th.emplace_back([&,t]{
                long mine=0;
                for(long i=0;i<EACH;i++){
                    if(mode==0) shared=shared+1;            // deliberate data race (demo only)
                    else if(mode==1){ std::lock_guard<std::mutex> l(m); shared=shared+1; }
                    else mine++;
                }
                local[t]=mine;
            });
            for(auto& x:th) x.join();
        });
        long total=shared; if(mode==2) for(long x:local) total+=x;
        const char* name[3]={"No mutex     ","With mutex   ","Local results"};
        std::cout<<name[mode]<<"  count="<<total<<" / "<<EACH*4<<"  time="<<ms<<" ms\n";
    }
}

int main(int argc,char** argv){
    std::string cmd=argc>1?argv[1]:"";
    if(cmd=="race"){ race(); return 0; }
    if(cmd=="generate"){
        long n=argc>2?std::atol(argv[2]):1000000;
        std::ofstream f("dataset.csv"); std::mt19937 g(42);
        for(long i=0;i<n;i++)
            f<<CITIES[i%3]<<",2026-12-12 00:00:00,"<<(int)(g()%45)<<','<<(int)(g()%101)<<','
             <<(int)(g()%30)<<','<<(int)(g()%80)<<','<<(int)(g()%5000)<<'\n';
        std::cout<<"dataset.csv: "<<n<<" records\n"; return 0;
    }
    std::ifstream f(cmd.empty()?"dataset.csv":cmd.c_str());
    std::vector<Reading> v; std::string line; Reading r;
    double load=timeMs([&]{ while(std::getline(f,line)){
        if(!line.empty()&&line.back()=='\r') line.pop_back();
        if(parseReading(line,r)) v.push_back(r); } });
    if(v.empty()){ std::cerr<<"No data. Run: analyze generate 1000000\n"; return 1; }
    std::cout<<"Records: "<<v.size()<<"   File load: "<<load<<" ms   CPU threads: "
             <<std::thread::hardware_concurrency()<<"\n";
    const int RUNS=10; Result base, res;
    double serial=timeMs([&]{ for(int i=0;i<RUNS;i++) process(v,0,v.size(),base); })/RUNS;
    std::cout<<"Serial      "<<serial<<" ms   speedup 1.00\n";
    for(int T:{1,2,4,8}){
        double ms=timeMs([&]{ for(int i=0;i<RUNS;i++) res=parallel(v,T); })/RUNS;
        std::cout<<T<<" thread(s) "<<ms<<" ms   speedup "<<serial/ms
                 <<"   match: "<<(same(base,res)?"YES":"NO")<<"\n";
    }
    for(int c=0;c<3;c++){ const Stats& s=base.c[c]; if(!s.n) continue;
        std::cout<<CITIES[c]<<": avg "<<s.sum/s.n<<"  min "<<s.minT<<"  max "<<s.maxT
                 <<"  rain total "<<s.rain<<"  alerts "<<s.alerts<<"\n"; }
}
