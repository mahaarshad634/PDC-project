#include "common.h"
#include <fstream>
#include <iostream>
#include <mutex>
#include <thread>

std::mutex m;               // protects the CSV file, console and counters
std::ofstream csv;
int stored=0, rejected=0;

void handle(sock_t s){
    setTimeout(s,10);       // 10s without data = disconnected
    std::string buf, city="unknown"; char tmp[512]; int n;
    while((n=recv(s,tmp,sizeof tmp,0))>0){
        buf.append(tmp,n);
        size_t p;
        while((p=buf.find('\n'))!=std::string::npos){
            std::string line=buf.substr(0,p); buf.erase(0,p+1);
            Reading r;
            std::lock_guard<std::mutex> lock(m);
            if(!parseReading(line,r)){ std::cout<<"REJECTED ("<<++rejected<<"): "<<line<<std::endl; continue; }
            if(city=="unknown"){ city=CITIES[r.city]; std::cout<<"["<<city<<"] CONNECTED"<<std::endl; }
            csv<<line<<std::endl; stored++;
            std::cout<<"["<<city<<"] temp="<<r.temp<<" rain="<<r.rain<<" wind="<<r.wind<<" vis="<<r.vis;
            if(r.temp>40) std::cout<<"  ALERT: Heat";
            if(r.rain>20) std::cout<<"  ALERT: Heavy rain";
            if(r.wind>60) std::cout<<"  ALERT: High wind";
            if(r.vis<200) std::cout<<"  ALERT: Fog";
            std::cout<<std::endl;
        }
        if(buf.size()>4096) buf.clear();
    }
    closeSock(s);
    std::lock_guard<std::mutex> lock(m);
    std::cout<<"["<<city<<"] DISCONNECTED (stored="<<stored<<")"<<std::endl;
}

int main(){
    initNet();
    csv.open("weather_data.csv",std::ios::app);
    sock_t srv=socket(AF_INET,SOCK_STREAM,0);
    sockaddr_in a{}; a.sin_family=AF_INET; a.sin_addr.s_addr=INADDR_ANY; a.sin_port=htons(PORT);
    if(bind(srv,(sockaddr*)&a,sizeof a)!=0 || listen(srv,10)!=0){ std::cerr<<"Port "<<PORT<<" busy\n"; return 1; }
    std::cout<<"Server listening on port "<<PORT<<std::endl;
    while(true){
        sock_t c=accept(srv,nullptr,nullptr);
        if(c!=INVALID_SOCKET) std::thread(handle,c).detach();
    }
}
