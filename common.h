#pragma once

#include <cmath>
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

constexpr double HEAT_ALERT_TEMPERATURE = 40.0;
constexpr double COLD_ALERT_TEMPERATURE = 2.0;
constexpr double HEAVY_RAIN_ALERT = 20.0;
constexpr double HIGH_WIND_ALERT = 60.0;
constexpr double HIGH_HUMIDITY_ALERT = 90.0;
constexpr double FOG_ALERT_VISIBILITY = 200.0;
constexpr double CAUTION_VISIBILITY = 1000.0;
constexpr double CAUTION_TEMPERATURE = 35.0;

enum class RouteStatus
{
    Unknown,
    Safe,
    Caution,
    Delay
};

struct Reading
{
    int city;
    double temp;
    double humidity;
    double rain;
    double wind;
    double visibility;
};

struct AlertFlags
{
    bool heat = false;
    bool cold = false;
    bool heavyRain = false;
    bool highWind = false;
    bool highHumidity = false;
    bool fog = false;
};

inline AlertFlags getAlerts(const Reading& reading)
{
    AlertFlags alerts;
    alerts.heat = reading.temp > HEAT_ALERT_TEMPERATURE;
    alerts.cold = reading.temp < COLD_ALERT_TEMPERATURE;
    alerts.heavyRain = reading.rain > HEAVY_RAIN_ALERT;
    alerts.highWind = reading.wind > HIGH_WIND_ALERT;
    alerts.highHumidity = reading.humidity > HIGH_HUMIDITY_ALERT;
    alerts.fog = reading.visibility < FOG_ALERT_VISIBILITY;
    return alerts;
}

inline const char* getRiskName(const Reading& reading)
{
    if (reading.visibility < FOG_ALERT_VISIBILITY
        || reading.rain > HEAVY_RAIN_ALERT
        || reading.wind > HIGH_WIND_ALERT
        || reading.temp > HEAT_ALERT_TEMPERATURE)
    {
        return "Delay";
    }
    if (reading.visibility < CAUTION_VISIBILITY
        || reading.temp > CAUTION_TEMPERATURE
        || reading.humidity > HIGH_HUMIDITY_ALERT)
    {
        return "Caution";
    }
    return "Safe";
}

inline const char* getWeatherAdvice(const Reading& reading)
{
    if (reading.visibility < FOG_ALERT_VISIBILITY)
    {
        return "Low visibility: use fog lights and reduce speed.";
    }
    if (reading.rain > HEAVY_RAIN_ALERT)
    {
        return "Heavy rain: avoid unnecessary travel.";
    }
    if (reading.wind > HIGH_WIND_ALERT)
    {
        return "High wind: avoid unnecessary travel.";
    }
    if (reading.temp < COLD_ALERT_TEMPERATURE)
    {
        return "Cold conditions: wear warm clothing and limit exposure.";
    }
    if (reading.temp > 35.0)
    {
        return "Heat above 35 C: remain hydrated and limit exposure.";
    }
    if (reading.humidity > HIGH_HUMIDITY_ALERT)
    {
        return "High humidity: sensitive travelers should take care.";
    }
    return "Conditions are currently normal.";
}

inline int getAlertCount(const AlertFlags& alerts)
{
    return static_cast<int>(alerts.heat)
        + static_cast<int>(alerts.cold)
        + static_cast<int>(alerts.heavyRain)
        + static_cast<int>(alerts.highWind)
        + static_cast<int>(alerts.highHumidity)
        + static_cast<int>(alerts.fog);
}

inline RouteStatus getRouteStatus(const Reading& reading)
{
    const char* riskName = getRiskName(reading);
    if (std::string(riskName) == "Delay")
    {
        return RouteStatus::Delay;
    }
    if (std::string(riskName) == "Caution")
    {
        return RouteStatus::Caution;
    }
    return RouteStatus::Safe;
}

inline const char* routeStatusName(RouteStatus status)
{
    switch (status)
    {
        case RouteStatus::Delay:
            return "Delay";
        case RouteStatus::Caution:
            return "Caution";
        case RouteStatus::Safe:
            return "Safe";
        default:
            return "Unknown";
    }
}

inline RouteStatus worseRouteStatus(RouteStatus first, RouteStatus second)
{
    if (first == RouteStatus::Unknown || second == RouteStatus::Unknown)
    {
        return RouteStatus::Unknown;
    }
    if (first == RouteStatus::Delay || second == RouteStatus::Delay)
    {
        return RouteStatus::Delay;
    }
    if (first == RouteStatus::Caution || second == RouteStatus::Caution)
    {
        return RouteStatus::Caution;
    }
    return RouteStatus::Safe;
}

// Return apparent temperature in Celsius using the NOAA heat-index formula.
inline double getHeatIndex(const Reading& reading)
{
    double fahrenheit =
        reading.temp * 9.0 / 5.0 + 32.0;
    double relativeHumidity = reading.humidity;
    double simple =
        0.5 * (fahrenheit + 61.0
             + ((fahrenheit - 68.0) * 1.2)
             + (relativeHumidity * 0.094));

    double heatIndex = simple;
    if ((fahrenheit + simple) / 2.0 >= 80.0)
    {
        heatIndex =
            -42.379
            + 2.04901523 * fahrenheit
            + 10.14333127 * relativeHumidity
            - 0.22475541 * fahrenheit * relativeHumidity
            - 0.00683783 * fahrenheit * fahrenheit
            - 0.05481717 * relativeHumidity * relativeHumidity
            + 0.00122874 * fahrenheit * fahrenheit * relativeHumidity
            + 0.00085282 * fahrenheit * relativeHumidity * relativeHumidity
            - 0.00000199 * fahrenheit * fahrenheit
                           * relativeHumidity * relativeHumidity;

        if (relativeHumidity < 13.0
            && fahrenheit >= 80.0
            && fahrenheit <= 112.0)
        {
            heatIndex -= ((13.0 - relativeHumidity) / 4.0)
                * std::sqrt((17.0 - std::fabs(fahrenheit - 95.0)) / 17.0);
        }
        else if (relativeHumidity > 85.0
                 && fahrenheit >= 80.0
                 && fahrenheit <= 87.0)
        {
            heatIndex += ((relativeHumidity - 85.0) / 10.0)
                * ((87.0 - fahrenheit) / 5.0);
        }
    }
    return (heatIndex - 32.0) * 5.0 / 9.0;
}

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
        && reading.visibility >= 0
        && std::isfinite(reading.visibility);
}
