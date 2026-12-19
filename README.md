# Smart Weather PDC

A C++17 Parallel and Distributed Computing project for Windows (MSYS2 UCRT64).
It combines TCP weather clients, a multithreaded TCP server, shared alert/route
rules, parallel analysis, HTTP JSON endpoints, and a browser dashboard.

## Project Files

- `common.h`: network setup, cities, readings, shared alert thresholds, and route rules.
- `weather_analysis.h`: statistics, serial/parallel processing, result comparison, and timing.
- `server.cpp`: TCP server on port 8080 and HTTP/dashboard server on port 8081.
- `client.cpp`: sends simulated weather readings for Lahore, Karachi, or Islamabad.
- `live_client.py`: fetches current Open-Meteo data and sends it to the TCP server.
- `start_live.bat`: builds and starts the server and live client on Windows.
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

### Automatic Live Weather

Install Python 3 and MSYS2 UCRT64 with `g++` available on `PATH`, then double-click
`start_live.bat`. It builds and opens the server, then runs the live client using
`127.0.0.1`. To target a server on another computer, run
`start_live.bat <server_ip>` from Command Prompt. The dashboard remains at
`http://127.0.0.1:8081/` on the server computer.

The client requests current `temperature_2m` (°C), `relative_humidity_2m` (%),
`precipitation` (mm), `wind_speed_10m` (km/h), and `visibility` (m) from the
[Open-Meteo Forecast API](https://open-meteo.com/en/docs) for Lahore, Karachi,
and Islamabad. It checks the API-reported units and UTC timestamp before using a
reading. Successful fetches repeat every five minutes; each city's most recent
values are sent over its own TCP connection every two seconds with the original
source timestamp.

Failed or invalid fetches are reported and retried after 15 seconds. The client
does not substitute or generate weather values. Cached values are resent only
while their source timestamp is no more than 30 minutes old; after that, the
client closes that city's connection, making its routes `Unknown`. When the
source is reachable again, the client fetches fresh data and reconnects.

The dashboard identifies each city's `Live` or `Simulated` source and shows its
source data time, with an Open-Meteo attribution link. Live and simulated TCP
clients cannot be connected for the same city at the same time: the server
rejects the second, conflicting source with an error. Existing `client.exe`
fog and storm demonstrations continue to work; stop the demo for a city before
starting live data for that same city (and vice versa). The existing TCP reading
line format is unchanged; the live client declares its source once per
connection before sending readings.

The dashboard's optional city picker adds Faisalabad, Multan, Peshawar, Quetta,
Hyderabad, Gujranwala, or Sialkot to City Overview without asking for weather
values. It resolves the selected Pakistani city using the
[Open-Meteo Geocoding API](https://open-meteo.com/en/docs/geocoding-api), then
fetches and refreshes its current weather from the Forecast API every five
minutes. Additional city cards show the same current values, source timestamp,
risk, and advice; failed requests are reported and retried after 15 seconds.
These browser-added cities are for the dashboard overview and are not added to
the server's TCP `/latest`, route, or statistics data.

#### Live client test steps

1. Start `start_live.bat` and wait for the three successful fetch messages.
2. Open `http://127.0.0.1:8081/`. Confirm each city card shows source `Live`,
   its Open-Meteo source time, and current values; confirm the attribution link.
3. Expand “Add a Pakistani City”, select one of the listed cities, and click
   “Add Live Weather”. Confirm a new card appears with Open-Meteo data and its
   source timestamp. Add a different city to check that multiple cards can be
   shown, and use “Remove city” to remove one.
4. In a separate terminal, run `client.exe Lahore fog`. The server should report
   a clear different-source rejection and the live client should report it too.
   Stop the demo; live data continues on its next retry.
5. Stop the live client with `Ctrl+C`. Routes using that city should become
   `Unknown`. Run `client.exe Lahore fog` and confirm the card identifies it as
   `Simulated`; stop it before testing live data for Lahore again.
6. To test offline behavior, disconnect internet access before starting the live
   client. It reports fetch failures and retries without sending fabricated
   readings; with no prior connection, those cities remain disconnected and
   routes are `Unknown`. If internet is disconnected after a successful fetch,
   it keeps resending that timestamped reading only until it is 30 minutes old,
   then disconnects that city; fetch attempts continue every 15 seconds until
   fresh data is available.

## HTTP Endpoints

- `/latest`: latest reading per city
- `/status`: connection status per city
- `/alerts`: active alerts per city
- `/stats`: recent in-memory per-city parallel statistics
- `/routes`: Lahore-Islamabad and Lahore-Karachi status
- `/benchmark`: load time, serial time, and 1/2/4/8-thread benchmark
- `/reading`: submit a token-protected manual reading through the HTTP API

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
- optional add-city picker for seven additional Pakistani cities; it fetches
  their current conditions from Open-Meteo without manual weather entry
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
