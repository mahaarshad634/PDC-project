import json
import math
import select
import socket
import sys
import threading
import time
from datetime import datetime, timezone
from urllib.parse import urlencode
from urllib.request import Request, urlopen


SERVER_PORT = 8080
FETCH_INTERVAL_SECONDS = 5 * 60
FETCH_RETRY_SECONDS = 15
SEND_INTERVAL_SECONDS = 2
MAX_SOURCE_AGE_SECONDS = 30 * 60

CITY_COORDINATES = {
    "Lahore": (31.5204, 74.3587),
    "Karachi": (24.8607, 67.0011),
    "Islamabad": (33.6844, 73.0479),
}

CURRENT_UNITS = {
    "temperature_2m": "°C",
    "relative_humidity_2m": "%",
    "precipitation": "mm",
    "wind_speed_10m": "km/h",
    "visibility": "m",
}

VALUE_RANGES = {
    "temperature_2m": (-30, 60),
    "relative_humidity_2m": (0, 100),
    "precipitation": (0, 500),
    "wind_speed_10m": (0, 250),
    "visibility": (0, math.inf),
}


def fetch_city(city, coordinates):
    parameters = {
        "latitude": coordinates[0],
        "longitude": coordinates[1],
        "current": ",".join(CURRENT_UNITS),
        "temperature_unit": "celsius",
        "wind_speed_unit": "kmh",
        "precipitation_unit": "mm",
        "timezone": "UTC",
    }
    url = "https://api.open-meteo.com/v1/forecast?" + urlencode(parameters)
    request = Request(url, headers={"User-Agent": "weather-pdc-live-client/1.0"})
    with urlopen(request, timeout=10) as response:
        payload = json.load(response)

    if payload.get("utc_offset_seconds") != 0:
        raise ValueError(f"{city}: API did not return UTC timestamps")

    units = payload.get("current_units", {})
    for field, expected_unit in CURRENT_UNITS.items():
        if units.get(field) != expected_unit:
            raise ValueError(
                f"{city}: unexpected unit for {field}: {units.get(field)!r}"
            )

    current = payload.get("current")
    if not isinstance(current, dict):
        raise ValueError(f"{city}: API response has no current conditions")

    source_time = current.get("time")
    if not isinstance(source_time, str):
        raise ValueError(f"{city}: API response has no source timestamp")
    parsed_time = datetime.fromisoformat(source_time.replace("Z", "+00:00"))
    if parsed_time.tzinfo is None:
        parsed_time = parsed_time.replace(tzinfo=timezone.utc)
        source_time += "Z"
    else:
        parsed_time = parsed_time.astimezone(timezone.utc)

    age_seconds = (datetime.now(timezone.utc) - parsed_time).total_seconds()
    if age_seconds > MAX_SOURCE_AGE_SECONDS:
        raise ValueError(f"{city}: source data is older than 30 minutes")

    values = {}
    for field, (minimum, maximum) in VALUE_RANGES.items():
        value = current.get(field)
        if isinstance(value, bool) or not isinstance(value, (int, float)):
            raise ValueError(f"{city}: API response has no numeric {field}")
        if not math.isfinite(value) or not minimum <= value <= maximum:
            raise ValueError(f"{city}: API returned an invalid {field} value")
        values[field] = value

    return {
        "timestamp": source_time,
        "source_epoch": parsed_time.timestamp(),
        "values": values,
    }


def format_reading(city, reading):
    values = reading["values"]
    fields = (
        city,
        reading["timestamp"],
        values["temperature_2m"],
        values["relative_humidity_2m"],
        values["precipitation"],
        values["wind_speed_10m"],
        values["visibility"],
    )
    return (",".join(str(value) for value in fields) + "\n").encode("ascii")


def fetch_worker(city, coordinates, readings, readings_lock):
    while True:
        try:
            reading = fetch_city(city, coordinates)
            with readings_lock:
                readings[city] = reading
            print(f"{city}: received Open-Meteo data for {reading['timestamp']}",
                  flush=True)
            time.sleep(FETCH_INTERVAL_SECONDS)
        except Exception as error:
            print(f"{city}: fetch failed ({error}); retrying in "
                  f"{FETCH_RETRY_SECONDS} seconds", flush=True)
            time.sleep(FETCH_RETRY_SECONDS)


def send_reading(server_ip, city, reading, connections, source_announced):
    connection = connections[city]
    if connection is None:
        connection = socket.create_connection(
            (server_ip, SERVER_PORT), timeout=3
        )
        connection.settimeout(2)
        connections[city] = connection
        source_announced[city] = False

    message = format_reading(city, reading)
    if not source_announced[city]:
        message = b"SOURCE=Live\n" + message
    connection.sendall(message)
    source_announced[city] = True
    readable, _, _ = select.select([connection], [], [], 0.1)
    if readable:
        message = connection.recv(512)
        if not message:
            raise ConnectionError("server closed the connection")
        raise ConnectionError(message.decode("utf-8", errors="replace").strip())


def run(server_ip):
    readings = {city: None for city in CITY_COORDINATES}
    readings_lock = threading.Lock()
    for city, coordinates in CITY_COORDINATES.items():
        threading.Thread(
            target=fetch_worker,
            args=(city, coordinates, readings, readings_lock),
            daemon=True,
        ).start()

    connections = {city: None for city in CITY_COORDINATES}
    source_announced = {city: False for city in CITY_COORDINATES}
    next_send = {city: 0.0 for city in CITY_COORDINATES}

    try:
        while True:
            now = time.monotonic()
            with readings_lock:
                latest_readings = readings.copy()

            for city, reading in latest_readings.items():
                if reading is None:
                    continue
                if time.time() - reading["source_epoch"] > MAX_SOURCE_AGE_SECONDS:
                    connection = connections[city]
                    if connection is not None:
                        connection.close()
                        connections[city] = None
                        source_announced[city] = False
                        print(f"{city}: source data expired; disconnected",
                              flush=True)
                    continue
                if now < next_send[city]:
                    continue

                try:
                    send_reading(server_ip, city, reading, connections,
                                 source_announced)
                    next_send[city] = now + SEND_INTERVAL_SECONDS
                except (OSError, ConnectionError) as error:
                    connection = connections[city]
                    if connection is not None:
                        connection.close()
                        connections[city] = None
                    source_announced[city] = False
                    retry_seconds = (
                        30 if "different data source" in str(error) else 3
                    )
                    next_send[city] = now + retry_seconds
                    print(f"{city}: TCP connection failed ({error}); "
                          f"retrying in {retry_seconds} seconds", flush=True)

            time.sleep(0.2)
    except KeyboardInterrupt:
        print("Stopping live weather client.", flush=True)
    finally:
        for connection in connections.values():
            if connection is not None:
                connection.close()


def main():
    if len(sys.argv) != 2:
        print("Usage: python live_client.py <server_ip>", file=sys.stderr)
        return 2
    run(sys.argv[1])
    return 0


if __name__ == "__main__":
    sys.exit(main())
