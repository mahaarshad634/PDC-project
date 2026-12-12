#include "common.h"
#include "weather_analysis.h"
#include "httplib.h"
#include <cstdio>
#include <fstream>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace
{
    constexpr int HTTP_PORT = 8081;

    std::mutex outputMutex;
    std::ofstream weatherCsv;
    int storedCount = 0;
    int rejectedCount = 0;
    std::vector<Reading> recentReadings;
    Reading latestReadings[CITY_COUNT];
    bool hasLatestReading[CITY_COUNT] = {false, false, false};
    bool cityConnected[CITY_COUNT] = {false, false, false};

    std::string routeStatusFor(const Reading& reading)
    {
        if (reading.visibility < 200
            || reading.rain > 20
            || reading.wind > 60
            || reading.temp > 40)
        {
            return "Delay";
        }
        if (reading.visibility < 1000
            || reading.temp > 35
            || reading.humidity > 90)
        {
            return "Caution";
        }
        return "Safe";
    }

    std::string worseRouteStatus(const std::string& first,
                                 const std::string& second)
    {
        if (first == "Delay" || second == "Delay")
        {
            return "Delay";
        }
        if (first == "Caution" || second == "Caution")
        {
            return "Caution";
        }
        return "Safe";
    }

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
                latestReadings[reading.city] = reading;
                hasLatestReading[reading.city] = true;
                cityConnected[reading.city] = true;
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
        if (connectedCity != "unknown")
        {
            for (int cityIndex = 0; cityIndex < CITY_COUNT; ++cityIndex)
            {
                if (connectedCity == CITIES[cityIndex])
                {
                    cityConnected[cityIndex] = false;
                    break;
                }
            }
        }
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

    httplib::Server httpServer;

    httpServer.Get("/latest", [](const httplib::Request&, httplib::Response& response)
    {
        std::lock_guard<std::mutex> lock(outputMutex);
        std::ostringstream json;
        json << "{\"cities\":[";
        for (int cityIndex = 0; cityIndex < CITY_COUNT; ++cityIndex)
        {
            if (cityIndex > 0)
            {
                json << ',';
            }
            json << "{\"city\":\"" << CITIES[cityIndex] << "\"";
            if (hasLatestReading[cityIndex])
            {
                const Reading& reading = latestReadings[cityIndex];
                json << ",\"temp\":" << reading.temp
                     << ",\"humidity\":" << reading.humidity
                     << ",\"rain\":" << reading.rain
                     << ",\"wind\":" << reading.wind
                     << ",\"visibility\":" << reading.visibility;
            }
            json << '}';
        }
        json << "]}";
        response.set_content(json.str(), "application/json");
    });

    httpServer.Get("/status", [](const httplib::Request&, httplib::Response& response)
    {
        std::lock_guard<std::mutex> lock(outputMutex);
        std::ostringstream json;
        json << "{\"cities\":[";
        for (int cityIndex = 0; cityIndex < CITY_COUNT; ++cityIndex)
        {
            if (cityIndex > 0)
            {
                json << ',';
            }
            json << "{\"city\":\"" << CITIES[cityIndex] << "\""
                 << ",\"connected\":"
                 << (cityConnected[cityIndex] ? "true" : "false")
                 << '}';
        }
        json << "]}";
        response.set_content(json.str(), "application/json");
    });

    httpServer.Get("/alerts", [](const httplib::Request&, httplib::Response& response)
    {
        std::lock_guard<std::mutex> lock(outputMutex);
        std::ostringstream json;
        json << "{\"cities\":[";
        for (int cityIndex = 0; cityIndex < CITY_COUNT; ++cityIndex)
        {
            if (cityIndex > 0)
            {
                json << ',';
            }
            json << "{\"city\":\"" << CITIES[cityIndex] << "\",\"alerts\":[";
            if (hasLatestReading[cityIndex])
            {
                const AlertFlags alerts = getAlerts(latestReadings[cityIndex]);
                bool first = true;
                auto addAlert = [&json, &first](const char* name)
                {
                    if (!first)
                    {
                        json << ',';
                    }
                    first = false;
                    json << "\"" << name << "\"";
                };
                if (alerts.heat) addAlert("Heat");
                if (alerts.cold) addAlert("Cold");
                if (alerts.heavyRain) addAlert("Heavy rain");
                if (alerts.highWind) addAlert("High wind");
                if (alerts.highHumidity) addAlert("High humidity");
                if (alerts.fog) addAlert("Fog");
            }
            json << "]}";
        }
        json << "]}";
        response.set_content(json.str(), "application/json");
    });

    httpServer.Get("/routes", [](const httplib::Request&, httplib::Response& response)
    {
        std::lock_guard<std::mutex> lock(outputMutex);
        std::string routeJson[CITY_COUNT];

        for (int cityIndex = 0; cityIndex < CITY_COUNT; ++cityIndex)
        {
            if (!cityConnected[cityIndex] || !hasLatestReading[cityIndex])
            {
                routeJson[cityIndex] = "Unknown";
            }
            else
            {
                routeJson[cityIndex] =
                    routeStatusFor(latestReadings[cityIndex]);
            }
        }

        std::string lahoreIslamabad =
            !cityConnected[0] || !cityConnected[2]
                ? "Unknown"
                : worseRouteStatus(routeJson[0], routeJson[2]);
        std::string lahoreKarachi =
            !cityConnected[0] || !cityConnected[1]
                ? "Unknown"
                : worseRouteStatus(routeJson[0], routeJson[1]);

        std::ostringstream json;
        json << "{\"routes\":["
             << "{\"name\":\"Lahore-Islamabad\",\"status\":\""
             << lahoreIslamabad << "\"}"
             << ",{\"name\":\"Lahore-Karachi\",\"status\":\""
             << lahoreKarachi << "\"}"
             << "]}";
        response.set_content(json.str(), "application/json");
    });

    httpServer.Get("/benchmark", [](const httplib::Request&, httplib::Response& response)
    {
        std::vector<Reading> readings;
        double loadMilliseconds = 0.0;

        {
            std::lock_guard<std::mutex> lock(outputMutex);
            readings = recentReadings;
        }

        std::ifstream input("weather_data.csv");
        if (!input || input.peek() == std::ifstream::traits_type::eof())
        {
            input.close();
            input.open("dataset.csv");
        }
        if (input)
        {
            readings.clear();
            std::string line;
            Reading reading;
            loadMilliseconds = measureMilliseconds([&]
            {
                while (std::getline(input, line))
                {
                    if (!line.empty() && line.back() == '\r')
                    {
                        line.pop_back();
                    }
                    if (parseReading(line, reading))
                    {
                        readings.push_back(reading);
                    }
                }
            });
        }

        if (readings.empty())
        {
            response.set_content(
                "{\"record_count\":0,\"load_ms\":0.0,"
                "\"serial_ms\":null,\"threads\":[]}",
                "application/json");
            return;
        }

        Result baseResult;
        const double serialMilliseconds = measureMilliseconds([&]
        {
            processRange(readings, 0, readings.size(), baseResult);
        });

        std::ostringstream json;
        json << "{\"record_count\":" << readings.size()
             << ",\"load_ms\":" << loadMilliseconds
             << ",\"serial_ms\":" << serialMilliseconds
             << ",\"threads\":[";

        for (int threadIndex = 0; threadIndex < 4; ++threadIndex)
        {
            const int threadCount = 1 << threadIndex;
            Result parallelResult;
            const double parallelMilliseconds = measureMilliseconds([&]
            {
                parallelResult = processInParallel(readings, threadCount);
            });

            if (threadIndex > 0)
            {
                json << ',';
            }
            json << "{\"threads\":" << threadCount
                 << ",\"ms\":" << parallelMilliseconds
                 << ",\"speedup\":" << serialMilliseconds / parallelMilliseconds
                 << ",\"match\":"
                 << (resultsMatch(baseResult, parallelResult)
                         ? "true" : "false")
                 << '}';
        }
        json << "]}";
        response.set_content(json.str(), "application/json");
    });

    httpServer.set_mount_point("/", "./dashboard");

    std::thread httpThread([&httpServer]
    {
        std::cout << "HTTP server listening on port " << HTTP_PORT << '\n';
        // Simple server thread: HTTP requests can run beside TCP clients.
        httpServer.listen("0.0.0.0", HTTP_PORT);
    });
    httpThread.detach();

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
