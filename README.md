# Smart Weather PDC

A C++17 Parallel and Distributed Computing project for Windows (MSYS2 UCRT64).
It combines TCP weather clients, a multithreaded TCP server, shared alert/route
rules, parallel analysis, HTTP JSON endpoints, and a browser dashboard.

## Project Files

- `common.h`: network setup, cities, readings, shared alert thresholds, and route rules.
- `weather_analysis.h`: statistics, serial/parallel processing, result comparison, and timing.
- `server.cpp`: TCP server on port 8080 and HTTP/dashboard server on port 8081.
- `client.cpp`: sends simulated weather readings for Lahore, Karachi, or Islamabad.
- `analyze.cpp`: dataset generation, sequential vs parallel benchmarks, and race demo.
- `httplib.h`: single-header cpp-httplib HTTP library.
- `dashboard/index.html`: dashboard page.
- `dashboard/style.css`: dashboard styling.
- `dashboard/app.js`: API requests, charts, alerts, and benchmark button.
- `weather_data.csv`: live readings saved by the server.
- `dataset.csv`: generated benchmark data.

## Windows Build

Open an MSYS2 UCRT64 terminal in this folder:

```bash
g++ -std=c++17 -Wall -Wextra -Wpedantic -O2 server.cpp -o server.exe -lws2_32
g++ -std=c++17 -Wall -Wextra -Wpedantic -O2 client.cpp -o client.exe -lws2_32
g++ -std=c++17 -Wall -Wextra -Wpedantic -O2 analyze.cpp -o analyze.exe
```

The server is linked with Winsock and the HTTP library is header-only.

`/benchmark` always uses `dataset.csv` from the server working directory.
It never falls back to `weather_data.csv`. If `dataset.csv` is missing, the
endpoint returns HTTP 404 with `source_file` and an error message.

## Run the System

Use separate terminals.

Terminal 1:

```bash
./server.exe
```

Terminal 2:

```bash
./client.exe Lahore fog
```

Optional other clients:

```bash
./client.exe Karachi storm
./client.exe Islamabad normal
```

The TCP server listens on port `8080`.
The HTTP server and dashboard are available at:

```text
http://127.0.0.1:8081/
```

Press `Ctrl+C` to stop each client. Stopping a client marks that city disconnected
after its TCP connection is closed.

## HTTP Endpoints

- `/latest`: latest reading per city
- `/status`: connection status per city
- `/alerts`: active alerts per city
- `/stats`: recent in-memory per-city parallel statistics
- `/routes`: Lahore-Islamabad and Lahore-Karachi status
- `/benchmark`: load time, serial time, and 1/2/4/8-thread benchmark
- `/reading`: submit a manual weather reading from the dashboard

Example:

```bash
curl http://127.0.0.1:8081/status
curl http://127.0.0.1:8081/routes
curl http://127.0.0.1:8081/stats
curl http://127.0.0.1:8081/benchmark
curl -X POST -H "Authorization: Bearer $WEATHER_API_TOKEN" -d "city=Lahore&temp=25&humidity=60&rain=0&wind=10&visibility=5000" http://127.0.0.1:8081/reading
```

Set `WEATHER_API_TOKEN` before starting the server. `POST /reading` requires
`Authorization: Bearer <token>`; missing or incorrect tokens return 401.

## Parallel Analysis

Generate a dataset and run the benchmark:

```bash
./analyze.exe generate 1000000
./analyze.exe
```

Analyze a specific file:

```bash
./analyze.exe weather_data.csv
./analyze.exe dataset.csv
```

Test 100000, 1000000, and 5000000 generated records:

```bash
./analyze.exe test-sizes
```

The benchmark uses one warm-up run followed by ten timed runs for serial and
parallel processing. It reports average time, speedup, and efficiency
(speedup divided by thread count).

Demonstrate a data race, mutex protection, and thread-local accumulation:

```bash
./analyze.exe race
```

The benchmark prints serial and parallel timings, speedup, and whether the
parallel result matches the serial result. It does not contain invented timings.

## Route Rules

- `Delay`: visibility below `200 m`, rain above `20`, wind above `60`, or temperature above `40`.
- `Caution`: visibility below `1000 m`, temperature above `35`, or humidity above `90`.
- `Safe`: all route conditions are within safe thresholds.
- `Unknown`: either city in the route is disconnected.

For each route, the worst status of the two cities is displayed.

## Dashboard

Open `http://127.0.0.1:8081/` after starting the server.
The dashboard refreshes every three seconds and shows:

- Lahore, Karachi, and Islamabad cards
- risk badges and practical advice
- temperature and humidity charts
- active alert lists
- Lahore-Islamabad and Lahore-Karachi route statuses
- manual weather input for any of the three cities
- rain, wind, and visibility values for each city card
- a benchmark button and timing chart

## Threading and Synchronization

- A fixed-size pool of four `std::thread` workers handles TCP clients.
- A pool mutex and `std::condition_variable` protect the work queue and wake
  idle workers. The pool's in-flight count rejects extra clients once all four
  slots are occupied.
- Benchmark processing uses separate worker threads and is not counted against
  the four-client pool limit.
- A mutex protects the CSV file, counters, latest readings, connection status,
  and console output.
- Parallel analysis uses a local `Result` in each worker thread.
- Partial results are combined after all worker threads join.
- HTTP benchmark snapshots are copied under the mutex, then released before the
  benchmark runs.
