#pragma once

#include <cstdio>
#include <string>

#ifdef _WIN32
  #include <winsock2.h>
  #include <ws2tcpip.h>
  typedef SOCKET sock_t;

  inline void initNetwork()
  {
      WSADATA data;
      WSAStartup(MAKEWORD(2, 2), &data);
  }

  inline void closeSocket(sock_t socket)
  {
      closesocket(socket);
  }

  inline void setReceiveTimeout(sock_t socket, int seconds)
  {
      DWORD milliseconds = static_cast<DWORD>(seconds * 1000);
      setsockopt(socket, SOL_SOCKET, SO_RCVTIMEO,
                 reinterpret_cast<const char*>(&milliseconds),
                 sizeof milliseconds);
  }

  #define SEND_FLAGS 0
#else
  #include <arpa/inet.h>
  #include <sys/socket.h>
  #include <sys/time.h>
  #include <unistd.h>

  typedef int sock_t;
  #define INVALID_SOCKET (-1)

  inline void initNetwork() {}

  inline void closeSocket(sock_t socket)
  {
      close(socket);
  }

  inline void setReceiveTimeout(sock_t socket, int seconds)
  {
      timeval timeout{seconds, 0};
      setsockopt(socket, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout);
  }

  #define SEND_FLAGS MSG_NOSIGNAL
#endif

constexpr int SERVER_PORT = 8080;
constexpr int CITY_COUNT = 3;

struct Reading
{
    int city;
    double temp;
    double humidity;
    double rain;
    double wind;
    double visibility;
};

const char* const CITIES[3] = {"Lahore","Karachi","Islamabad"};

inline bool isInRange(double value, double minimum, double maximum)
{
    return value >= minimum && value <= maximum;
}

// line: city,timestamp,temp,humidity,rain,wind,visibility
inline bool parseReading(const std::string& line, Reading& reading)
{
    char cityName[20];
    char timestamp[32];
    int charactersUsed = 0;

    if (std::sscanf(line.c_str(),
                    "%19[^,],%31[^,],%lf,%lf,%lf,%lf,%lf%n",
                    cityName,
                    timestamp,
                    &reading.temp,
                    &reading.humidity,
                    &reading.rain,
                    &reading.wind,
                    &reading.visibility,
                    &charactersUsed) != 7)
    {
        return false;
    }

    if (charactersUsed != static_cast<int>(line.size()))
    {
        return false;
    }

    reading.city = -1;
    for (int index = 0; index < CITY_COUNT; ++index)
    {
        if (cityName == std::string(CITIES[index]))
        {
            reading.city = index;
        }
    }

    return reading.city >= 0
        && isInRange(reading.temp, -30, 60)
        && isInRange(reading.humidity, 0, 100)
        && isInRange(reading.rain, 0, 500)
        && isInRange(reading.wind, 0, 250)
        && isInRange(reading.visibility, 0, 20000);
}
