#include "common.h"
#include "weather_analysis.h"
#include <fstream>
#include <iostream>
#include <mutex>
#include <thread>
#include <vector>

namespace
{
    std::mutex outputMutex;
    std::ofstream weatherCsv;
    int storedCount = 0;
    int rejectedCount = 0;
    std::vector<Reading> recentReadings;

    void printAlerts(const Reading& reading)
    {
        const AlertFlags alerts = getAlerts(reading);

        if (alerts.heat)
        {
            std::cout << "  ALERT: Heat";
        }
        if (alerts.cold)
        {
            std::cout << "  ALERT: Cold";
        }
        if (alerts.heavyRain)
        {
            std::cout << "  ALERT: Heavy rain";
        }
        if (alerts.highWind)
        {
            std::cout << "  ALERT: High wind";
        }
        if (alerts.highHumidity)
        {
            std::cout << "  ALERT: High humidity";
        }
        if (alerts.fog)
        {
            std::cout << "  ALERT: Fog";
        }
        std::cout << '\n';
    }

    void handleClient(sock_t clientSocket)
    {
        setReceiveTimeout(clientSocket, 10);

        std::string receivedData;
        std::string connectedCity = "unknown";
        char receiveBuffer[512];
        int receivedBytes;
        std::vector<Reading> snapshot;
        bool snapshotReady = false;

        while ((receivedBytes = recv(clientSocket, receiveBuffer,
                                     sizeof receiveBuffer, 0)) > 0)
        {
            receivedData.append(receiveBuffer, receivedBytes);
            snapshotReady = false;

            size_t lineEnd;
            while ((lineEnd = receivedData.find('\n')) != std::string::npos)
            {
                std::string line = receivedData.substr(0, lineEnd);
                receivedData.erase(0, lineEnd + 1);
                Reading reading;

                std::lock_guard<std::mutex> lock(outputMutex);
                if (!parseReading(line, reading))
                {
                    std::cout << "REJECTED (" << ++rejectedCount
                              << "): " << line << std::endl;
                    continue;
                }

                if (connectedCity == "unknown")
                {
                    connectedCity = CITIES[reading.city];
                    std::cout << "[" << connectedCity << "] CONNECTED" << std::endl;
                }

                weatherCsv << line << '\n';
                weatherCsv.flush();
                ++storedCount;
                recentReadings.push_back(reading);
                std::cout << "[" << connectedCity
                          << "] temp=" << reading.temp
                          << " rain=" << reading.rain
                          << " wind=" << reading.wind
                          << " vis=" << reading.visibility;
                printAlerts(reading);

                if (storedCount % 100 == 0)
                {
                    snapshot = recentReadings;
                    snapshotReady = true;
                }
            }

            // Shared parallel processing runs after the mutex is released.
            if (snapshotReady)
            {
                (void)processInParallel(snapshot, 4);
                snapshotReady = false;
            }

            if (receivedData.size() > 4096)
            {
                receivedData.clear();
            }
        }

        closeSocket(clientSocket);
        std::lock_guard<std::mutex> lock(outputMutex);
        std::cout << "[" << connectedCity << "] DISCONNECTED (stored="
                  << storedCount << ")\n";
    }
}

int main()
{
    initNetwork();
    weatherCsv.open("weather_data.csv", std::ios::app);
    if (!weatherCsv)
    {
        std::cerr << "Could not open weather_data.csv\n";
        return 1;
    }

    sock_t serverSocket = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = INADDR_ANY;
    address.sin_port = htons(SERVER_PORT);

    if (bind(serverSocket, reinterpret_cast<sockaddr*>(&address),
             sizeof address) != 0
        || listen(serverSocket, 10) != 0)
    {
        std::cerr << "Port " << SERVER_PORT << " is already busy\n";
        closeSocket(serverSocket);
        return 1;
    }

    std::cout << "Server listening on port " << SERVER_PORT << '\n';
    while (true)
    {
        sock_t clientSocket = accept(serverSocket, nullptr, nullptr);
        if (clientSocket != INVALID_SOCKET)
        {
            std::thread(handleClient, clientSocket).detach();
        }
    }
}
