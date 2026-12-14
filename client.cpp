#include "common.h"
#include <chrono>
#include <cstring>
#include <ctime>
#include <iostream>
#include <random>
#include <thread>

namespace
{
    bool isValidCity(const std::string& city)
    {
        for (int index = 0; index < CITY_COUNT; ++index)
        {
            if (city == CITIES[index])
            {
                return true;
            }
        }
        return false;
    }

    bool isValidMode(const std::string& mode)
    {
        return mode == "normal" || mode == "storm" || mode == "fog";
    }

    double temperatureForCity(const std::string& city)
    {
        if (city == "Karachi")
        {
            return 27.0;
        }
        if (city == "Lahore")
        {
            return 18.0;
        }
        return 16.0;
    }

    void formatReading(char* line,
                       size_t lineSize,
                       const std::string& city,
                       const std::string& mode,
                       double baseTemperature,
                       std::mt19937& generator)
    {
        std::uniform_real_distribution<double> randomOffset(-1.0, 1.0);
        char timestamp[32];
        std::time_t now = std::time(nullptr);
        std::strftime(timestamp, sizeof timestamp, "%Y-%m-%d %H:%M:%S",
                      std::localtime(&now));

        const bool storm = mode == "storm";
        const bool fog = mode == "fog";
        const double temperature = baseTemperature + randomOffset(generator) * 2.0;
        const double humidity = (storm || fog)
            ? 94.0 + randomOffset(generator)
            : 55.0 + randomOffset(generator) * 8.0;
        const double rain = storm ? 26.0 + randomOffset(generator) * 3.0 : 0.0;
        const double wind = storm
            ? 68.0 + randomOffset(generator) * 4.0
            : 12.0 + randomOffset(generator) * 4.0;
        const double visibility = fog
            ? 120.0 + randomOffset(generator) * 40.0
            : 5000.0;

        std::snprintf(line, lineSize, "%s,%s,%.1f,%.0f,%.1f,%.1f,%.0f\n",
                      city.c_str(), timestamp, temperature, humidity,
                      rain, wind, visibility);
    }
}

// Usage: client Lahore [normal|storm|fog] [server_ip]
int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::cout << "Usage: client <Lahore|Karachi|Islamabad> "
                     "[normal|storm|fog] [ip]\n";
        return 1;
    }

    const std::string city = argv[1];
    const std::string mode = argc > 2 ? argv[2] : "normal";
    const char* serverIp = argc > 3 ? argv[3] : "127.0.0.1";

    if (!isValidCity(city) || !isValidMode(mode))
    {
        std::cerr << "Invalid city or weather mode\n";
        return 1;
    }

    std::mt19937 generator(static_cast<unsigned>(
        std::time(nullptr) + city.size()));
    initNetwork();

    while (true)
    {
        sock_t socket = ::socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port = htons(SERVER_PORT);
        address.sin_addr.s_addr = inet_addr(serverIp);

        if (connect(socket, reinterpret_cast<sockaddr*>(&address),
                    sizeof address) == 0)
        {
            setReceiveTimeout(socket, 1);
            char rejectMessage[256];
            const int rejectBytes =
                recv(socket, rejectMessage, sizeof rejectMessage - 1, 0);
            if (rejectBytes > 0)
            {
                rejectMessage[rejectBytes] = '\0';
                std::cerr << rejectMessage << std::flush;
                closeSocket(socket);
                std::cout << "Retrying in 3 seconds...\n";
                std::this_thread::sleep_for(std::chrono::seconds(3));
                continue;
            }
            setReceiveTimeout(socket, 10);
            std::cout << city << " connected\n";

            while (true)
            {
                char line[160];
                formatReading(line, sizeof line, city, mode,
                              temperatureForCity(city), generator);
                const int length = static_cast<int>(std::strlen(line));

                if (send(socket, line, length, SEND_FLAGS) != length)
                {
                    break;
                }

                std::cout << line << std::flush;
                std::this_thread::sleep_for(std::chrono::seconds(2));
            }
        }

        closeSocket(socket);
        std::cout << "Retrying in 3 seconds...\n";
        std::this_thread::sleep_for(std::chrono::seconds(3));
    }
}
