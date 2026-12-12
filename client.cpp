#include "common.h"
#include <chrono>
#include <ctime>
#include <iostream>
#include <random>
#include <thread>

// usage: client Lahore [normal|storm|fog] [server_ip]
int main(int argc,char** argv){
    if(argc<2){ std::cout<<"usage: client <Lahore|Karachi|Islamabad> [normal|storm|fog] [ip]\n"; return 1; }
    std::string city=argv[1], mode=argc>2?argv[2]:"normal";
    const char* ip=argc>3?argv[3]:"127.0.0.1";
    double base = city=="Karachi"?27 : city=="Lahore"?18 : 16;
    std::mt19937 gen((unsigned)std::time(nullptr)+city.size());
    std::uniform_real_distribution<double> d(-1,1);
    initNet();
    while(true){
        sock_t s=socket(AF_INET,SOCK_STREAM,0);
        sockaddr_in a{}; a.sin_family=AF_INET; a.sin_port=htons(PORT); a.sin_addr.s_addr=inet_addr(ip);
        if(connect(s,(sockaddr*)&a,sizeof a)==0){
            std::cout<<city<<" connected"<<std::endl;
            while(true){
                char ts[32], line[160]; std::time_t t=std::time(nullptr);
                std::strftime(ts,sizeof ts,"%Y-%m-%d %H:%M:%S",std::localtime(&t));
                bool storm=mode=="storm", fog=mode=="fog";
                int len=std::snprintf(line,sizeof line,"%s,%s,%.1f,%.0f,%.1f,%.1f,%.0f\n",
                    city.c_str(),ts,base+d(gen)*2,(storm||fog)?94+d(gen):55+d(gen)*8,
                    storm?26+d(gen)*3:0.0, storm?68+d(gen)*4:12+d(gen)*4, fog?120+d(gen)*40:5000.0);
                if(send(s,line,len,SEND_FLAGS)!=len) break;
                std::cout<<line<<std::flush;
                std::this_thread::sleep_for(std::chrono::seconds(2));
            }
        }
        closeSock(s);
        std::cout<<"Retrying in 3s..."<<std::endl;
        std::this_thread::sleep_for(std::chrono::seconds(3));
    }
}
