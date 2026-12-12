#include "common.h"
#include "weather_analysis.h"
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

namespace
{
    void runRaceDemo()
    {
        constexpr long READINGS_PER_THREAD = 5000000;
        std::mutex sharedMutex;

        for (int mode = 0; mode < 3; ++mode)
        {
            volatile long sharedCount = 0;
            std::vector<long> localCounts(4, 0);
            std::vector<std::thread> threads;

            const double milliseconds = measureMilliseconds([&]
            {
                for (int threadIndex = 0; threadIndex < 4; ++threadIndex)
                {
                    threads.emplace_back([&, threadIndex]
                    {
                        long localCount = 0;
                        for (long reading = 0;
                             reading < READINGS_PER_THREAD;
                             ++reading)
                        {
                            if (mode == 0)
                            {
                                // Deliberate race demonstration.
                                sharedCount = sharedCount + 1;
                            }
                            else if (mode == 1)
                            {
                                std::lock_guard<std::mutex> lock(sharedMutex);
                                sharedCount = sharedCount + 1;
                            }
                            else
                            {
                                ++localCount;
                            }
                        }
                        localCounts[threadIndex] = localCount;
                    });
                }

                for (std::thread& thread : threads)
                {
                    thread.join();
                }
            });

            long total = sharedCount;
            if (mode == 2)
            {
                for (long localCount : localCounts)
                {
                    total += localCount;
                }
            }

            const char* names[3] = {
                "No mutex     ",
                "With mutex   ",
                "Local results"
            };
            std::cout << names[mode]
                      << "  count=" << total
                      << " / " << READINGS_PER_THREAD * 4
                      << "  time=" << milliseconds << " ms\n";
        }
    }

    bool generateDataset(long recordCount)
    {
        std::ofstream output("dataset.csv");
        if (!output)
        {
            std::cerr << "Could not create dataset.csv\n";
            return false;
        }

        std::mt19937 generator(42);
        for (long index = 0; index < recordCount; ++index)
        {
            output << CITIES[index % CITY_COUNT]
                   << ",2026-12-12 00:00:00,"
                   << static_cast<int>(generator() % 45) << ','
                   << static_cast<int>(generator() % 101) << ','
                   << static_cast<int>(generator() % 30) << ','
                   << static_cast<int>(generator() % 80) << ','
                   << static_cast<int>(generator() % 5000) << '\n';
        }

        std::cout << "dataset.csv: " << recordCount << " records\n";
        return true;
    }
}

int main(int argc, char** argv)
{
    const std::string command = argc > 1 ? argv[1] : "";

    if (command == "race")
    {
        runRaceDemo();
        return 0;
    }

    if (command == "generate")
    {
        const long recordCount =
            argc > 2 ? std::atol(argv[2]) : 1000000;
        return generateDataset(recordCount) ? 0 : 1;
    }

    const std::string filename = command.empty() ? "dataset.csv" : command;
    std::ifstream input(filename);
    if (!input)
    {
        std::cerr << "Could not open " << filename << "\n";
        return 1;
    }

    std::vector<Reading> readings;
    std::string line;
    Reading reading;
    const double loadMilliseconds = measureMilliseconds([&]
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

    if (readings.empty())
    {
        std::cerr << "No data. Run: analyze generate 1000000\n";
        return 1;
    }

    std::cout << "Records: " << readings.size()
              << "   File load: " << loadMilliseconds << " ms"
              << "   CPU threads: " << std::thread::hardware_concurrency()
              << '\n';

    constexpr int RUN_COUNT = 10;
    Result baseResult;
    Result parallelResult;

    const double serialMilliseconds = measureMilliseconds([&]
    {
        for (int run = 0; run < RUN_COUNT; ++run)
        {
            processRange(readings, 0, readings.size(), baseResult);
        }
    }) / RUN_COUNT;

    std::cout << "Serial      " << serialMilliseconds
              << " ms   speedup 1.00\n";

    for (int threadCount : {1, 2, 4, 8})
    {
        const double parallelMilliseconds = measureMilliseconds([&]
        {
            for (int run = 0; run < RUN_COUNT; ++run)
            {
                parallelResult =
                    processInParallel(readings, threadCount);
            }
        }) / RUN_COUNT;

        std::cout << threadCount << " thread(s) "
                  << parallelMilliseconds << " ms   speedup "
                  << serialMilliseconds / parallelMilliseconds
                  << "   match: "
                  << (resultsMatch(baseResult, parallelResult) ? "YES" : "NO")
                  << '\n';
    }

    for (int cityIndex = 0; cityIndex < CITY_COUNT; ++cityIndex)
    {
        const Stats& stats = baseResult.cities[cityIndex];
        if (stats.count == 0)
        {
            continue;
        }

        std::cout << CITIES[cityIndex]
                  << ": avg " << stats.temperatureSum / stats.count
                  << "  min " << stats.minimumTemperature
                  << "  max " << stats.maximumTemperature
                  << "  rain total " << stats.rainSum
                  << "  alerts " << stats.alertCount << '\n';
    }

    return 0;
}
