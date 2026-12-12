#pragma once
#include <cstdio>
#include <string>
#ifdef _WIN32
  #include <winsock2.h>
  #include <ws2tcpip.h>
  typedef SOCKET sock_t;
  inline void initNet(){ WSADATA w; WSAStartup(MAKEWORD(2,2), &w); }
  inline void closeSock(sock_t s){ closesocket(s); }
  inline void setTimeout(sock_t s,int sec){ DWORD ms=sec*1000; setsockopt(s,SOL_SOCKET,SO_RCVTIMEO,(const char*)&ms,sizeof ms); }
  #define SEND_FLAGS 0
#else
  #include <arpa/inet.h>
  #include <sys/socket.h>
  #include <sys/time.h>
  #include <unistd.h>
  typedef int sock_t;
  #define INVALID_SOCKET (-1)
  inline void initNet(){}
  inline void closeSock(sock_t s){ close(s); }
  inline void setTimeout(sock_t s,int sec){ timeval t{sec,0}; setsockopt(s,SOL_SOCKET,SO_RCVTIMEO,&t,sizeof t); }
  #define SEND_FLAGS MSG_NOSIGNAL
#endif

const int PORT = 8080;

struct Reading { int city; double temp, hum, rain, wind, vis; };
const char* const CITIES[3] = {"Lahore","Karachi","Islamabad"};

inline bool inRange(double v,double lo,double hi){ return v>=lo && v<=hi; }

// line: city,timestamp,temp,humidity,rain,wind,visibility
inline bool parseReading(const std::string& line, Reading& r){
    char city[20], ts[32]; int used=0;
    if(std::sscanf(line.c_str(),"%19[^,],%31[^,],%lf,%lf,%lf,%lf,%lf%n",
        city,ts,&r.temp,&r.hum,&r.rain,&r.wind,&r.vis,&used)!=7) return false;
    if(used!=(int)line.size()) return false;
    r.city=-1;
    for(int i=0;i<3;i++) if(std::string(city)==CITIES[i]) r.city=i;
    return r.city>=0 && inRange(r.temp,-30,60) && inRange(r.hum,0,100) &&
           inRange(r.rain,0,500) && inRange(r.wind,0,250) && inRange(r.vis,0,20000);
}
