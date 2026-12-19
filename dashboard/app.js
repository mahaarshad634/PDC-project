const cityNames = ["Lahore", "Karachi", "Islamabad"];
const history = {
    Lahore: [],
    Karachi: [],
    Islamabad: []
};
const additionalCities = new Map();
const additionalCityNames = new Set([
    "Faisalabad",
    "Multan",
    "Peshawar",
    "Quetta",
    "Hyderabad",
    "Gujranwala",
    "Sialkot"
]);
const additionalCityRefreshMs = 5 * 60 * 1000;
const additionalCityRetryMs = 15 * 1000;
const maximumSourceAgeMs = 30 * 60 * 1000;
const openMeteoUnits = {
    temperature_2m: "°C",
    relative_humidity_2m: "%",
    precipitation: "mm",
    wind_speed_10m: "km/h",
    visibility: "m"
};

async function fetchJson(path) {
    const response = await fetch(path);
    if (!response.ok) {
        throw new Error(`${path} returned ${response.status}`);
    }
    return response.json();
}

async function findPakistaniCity(name) {
    const query = new URLSearchParams({
        name,
        count: "10",
        language: "en",
        format: "json",
        countryCode: "PK"
    });
    const response = await fetchJson(
        `https://geocoding-api.open-meteo.com/v1/search?${query}`
    );
    const place = (response.results || []).find(result =>
        result.country_code === "PK"
        && result.name.toLowerCase() === name.toLowerCase()
    );
    if (!place) {
        throw new Error(`${name} was not found in Pakistan.`);
    }

    return {
        name: place.name,
        region: place.admin1 || "Pakistan",
        latitude: place.latitude,
        longitude: place.longitude
    };
}

function getAdditionalCityRisk(reading) {
    if (reading.visibility < 200 || reading.rain > 20
        || reading.wind > 60 || reading.temp > 40) {
        return "Delay";
    }
    if (reading.visibility < 1000 || reading.temp > 35
        || reading.humidity > 90) {
        return "Caution";
    }
    return "Safe";
}

function getAdditionalCityAdvice(reading) {
    if (reading.visibility < 200) {
        return "Low visibility: use fog lights and reduce speed.";
    }
    if (reading.rain > 20) {
        return "Heavy rain: avoid unnecessary travel.";
    }
    if (reading.wind > 60) {
        return "High wind: avoid unnecessary travel.";
    }
    if (reading.temp < 2) {
        return "Cold conditions: wear warm clothing and limit exposure.";
    }
    if (reading.temp > 35) {
        return "Heat above 35 C: remain hydrated and limit exposure.";
    }
    if (reading.humidity > 90) {
        return "High humidity: sensitive travelers should take care.";
    }
    return "Conditions are currently normal.";
}

async function fetchAdditionalCityWeather(city) {
    const query = new URLSearchParams({
        latitude: city.place.latitude,
        longitude: city.place.longitude,
        current: Object.keys(openMeteoUnits).join(","),
        temperature_unit: "celsius",
        wind_speed_unit: "kmh",
        precipitation_unit: "mm",
        timezone: "UTC"
    });
    const response = await fetchJson(
        `https://api.open-meteo.com/v1/forecast?${query}`
    );
    if (response.utc_offset_seconds !== 0) {
        throw new Error("Open-Meteo did not return a UTC timestamp.");
    }
    for (const [field, unit] of Object.entries(openMeteoUnits)) {
        if (response.current_units?.[field] !== unit) {
            throw new Error(`Open-Meteo returned an unexpected unit for ${field}.`);
        }
    }

    const current = response.current;
    if (!current || typeof current.time !== "string") {
        throw new Error("Open-Meteo returned no current weather data.");
    }
    const sourceTimestamp = /(?:Z|[+-]\d{2}:\d{2})$/i.test(current.time)
        ? current.time
        : `${current.time}Z`;
    const timestamp = new Date(sourceTimestamp);
    if (Number.isNaN(timestamp.getTime())) {
        throw new Error("Open-Meteo returned an invalid source timestamp.");
    }
    if (Date.now() - timestamp.getTime() > maximumSourceAgeMs) {
        throw new Error("Open-Meteo source data is older than 30 minutes.");
    }

    const values = {
        temp: current.temperature_2m,
        humidity: current.relative_humidity_2m,
        rain: current.precipitation,
        wind: current.wind_speed_10m,
        visibility: current.visibility
    };
    const bounds = {
        temp: [-30, 60],
        humidity: [0, 100],
        rain: [0, 500],
        wind: [0, 250],
        visibility: [0, Number.POSITIVE_INFINITY]
    };
    for (const [field, value] of Object.entries(values)) {
        const [minimum, maximum] = bounds[field];
        if (typeof value !== "number" || !Number.isFinite(value)
            || value < minimum || value > maximum) {
            throw new Error(`Open-Meteo returned an invalid ${field} value.`);
        }
    }

    const reading = {
        ...values,
        timestamp: sourceTimestamp,
        source: "Live"
    };
    reading.risk = getAdditionalCityRisk(reading);
    reading.advice = getAdditionalCityAdvice(reading);
    city.reading = reading;
    city.error = "";
    city.nextFetchAt = Date.now() + additionalCityRefreshMs;
}

function createAdditionalCityCard(city) {
    const card = document.createElement("article");
    card.className = "city-card";
    const reading = city.reading
        && Date.now() - new Date(city.reading.timestamp).getTime() <= maximumSourceAgeMs
        ? city.reading
        : null;
    const risk = reading ? reading.risk : "Unknown";

    const header = document.createElement("div");
    header.className = "city-card-header";
    const title = document.createElement("h3");
    title.textContent = `${city.place.name}, ${city.place.region}`;
    const badge = document.createElement("span");
    badge.className = `badge risk-${risk.toLowerCase()}`;
    badge.textContent = risk;
    header.append(title, badge);
    card.appendChild(header);

    const values = document.createElement("div");
    values.className = "city-values";
    const entries = [
        ["Temperature", reading ? `${reading.temp.toFixed(1)}°C` : "--"],
        ["Humidity", reading ? `${Math.round(reading.humidity)}%` : "--"],
        ["Precipitation (mm)", reading ? reading.rain.toFixed(1) : "--"],
        ["Wind (km/h)", reading ? reading.wind.toFixed(1) : "--"],
        ["Visibility", reading ? `${Math.round(reading.visibility)} m` : "--"]
    ];
    for (const [label, value] of entries) {
        const item = document.createElement("div");
        item.className = "city-value";
        const strong = document.createElement("strong");
        strong.textContent = value;
        const caption = document.createElement("span");
        caption.textContent = label;
        item.append(strong, caption);
        values.appendChild(item);
    }
    card.appendChild(values);

    const advice = document.createElement("p");
    advice.className = "advice";
    advice.textContent = reading
        ? reading.advice
        : (city.error || "Fetching weather data from Open-Meteo...");
    card.appendChild(advice);

    const sourceMeta = document.createElement("p");
    sourceMeta.className = "source-meta";
    sourceMeta.textContent = reading
        ? `Source: Live · Data time: ${reading.timestamp}`
        : "Source: Open-Meteo · Waiting for current data";
    card.appendChild(sourceMeta);

    const removeButton = document.createElement("button");
    removeButton.className = "remove-city";
    removeButton.type = "button";
    removeButton.textContent = "Remove city";
    removeButton.addEventListener("click", () => {
        additionalCities.delete(city.place.name);
        renderAdditionalCities();
    });
    card.appendChild(removeButton);
    return card;
}

function renderAdditionalCities() {
    const cityGrid = document.getElementById("city-grid");
    cityGrid.querySelectorAll("[data-additional-city]").forEach(card =>
        card.remove()
    );
    additionalCities.forEach(city => {
        const card = createAdditionalCityCard(city);
        card.dataset.additionalCity = "true";
        cityGrid.appendChild(card);
    });
}

function refreshAdditionalCities() {
    additionalCities.forEach(city => {
        if (city.fetching || Date.now() < city.nextFetchAt) {
            return;
        }
        city.fetching = true;
        fetchAdditionalCityWeather(city)
            .catch(error => {
                city.error = `Weather unavailable: ${error.message}`;
                city.nextFetchAt = Date.now() + additionalCityRetryMs;
                console.error(`Could not refresh ${city.place.name}:`, error);
            })
            .finally(() => {
                city.fetching = false;
                renderAdditionalCities();
            });
    });
}

async function refreshDashboard() {
    try {
        const [latest, status, alerts, stats] = await Promise.all([
            fetchJson("/latest"),
            fetchJson("/status"),
            fetchJson("/alerts"),
            fetchJson("/stats")
        ]);
        const alertByCity = Object.fromEntries(
            alerts.cities.map(item => [item.city, item.alerts])
        );
        const statusByCity = Object.fromEntries(
            status.cities.map(item => [item.city, item])
        );

        const cityGrid = document.getElementById("city-grid");
        cityGrid.innerHTML = "";

        latest.cities.forEach(city => {
            const reading = city.temp === undefined ? null : city;
            const cityAlerts = alertByCity[city.city] || [];
            const cityStatus = statusByCity[city.city];
            const risk = cityStatus && cityStatus.connected
                ? (reading.risk || "Unknown")
                : "Unknown";
            const badge = cityStatus && cityStatus.source === "Manual"
                ? "Manual"
                : risk;

            if (reading) {
                history[city.city].push(reading);
                if (history[city.city].length > 12) {
                    history[city.city].shift();
                }
            }

            const card = document.createElement("article");
            card.className = "city-card";
            card.innerHTML = `
                <div class="city-card-header">
                    <h3>${city.city}</h3>
                    <span class="badge ${badge === "Manual" ? "risk-caution" : `risk-${risk.toLowerCase()}`}">${badge}</span>
                </div>
                <div class="city-values">
                    <div class="city-value">
                        <strong>${reading ? `${reading.temp.toFixed(1)}°C` : "--"}</strong>
                        <span>Temperature</span>
                    </div>
                    <div class="city-value">
                        <strong>${reading ? `${Math.round(reading.humidity)}%` : "--"}</strong>
                        <span>Humidity</span>
                    </div>
                    <div class="city-value">
                        <strong>${reading ? `${reading.rain.toFixed(1)}` : "--"}</strong>
                        <span>Precipitation (mm)</span>
                    </div>
                    <div class="city-value">
                        <strong>${reading ? `${reading.wind.toFixed(1)}` : "--"}</strong>
                        <span>Wind (km/h)</span>
                    </div>
                    <div class="city-value">
                        <strong>${reading ? `${Math.round(reading.visibility)} m` : "--"}</strong>
                        <span>Visibility</span>
                    </div>
                </div>
                <p class="advice">${reading ? reading.advice : "Connect a client to receive local conditions."}</p>
            `;
            const sourceMeta = document.createElement("p");
            sourceMeta.className = "source-meta";
            sourceMeta.textContent = `Source: ${city.source || "Disconnected"}`
                + (city.timestamp ? ` · Data time: ${city.timestamp}` : "");
            card.appendChild(sourceMeta);
            cityGrid.appendChild(card);
        });
        renderAdditionalCities();

        const alertList = document.getElementById("alerts-list");
        alertList.innerHTML = "";
        latest.cities.forEach(city => {
            const cityAlerts = alertByCity[city.city] || [];
            const row = document.createElement("div");
            row.className = "alert-row";
            row.innerHTML = `
                <strong>${city.city}</strong>
                <span>${cityAlerts.length ? cityAlerts.join(", ") : "No active alerts"}</span>
            `;
            alertList.appendChild(row);
        });

        const routeData = await fetchJson("/routes");
        const routeList = document.getElementById("routes-list");
        routeList.innerHTML = "";
        routeData.routes.forEach(route => {
            const row = document.createElement("div");
            row.className = "route-row";
            row.innerHTML = `
                <strong>${route.name}</strong>
                <span class="status-badge risk-${route.status.toLowerCase()}">${route.status}</span>
            `;
            routeList.appendChild(row);
        });

        const statsGrid = document.getElementById("stats-grid");
        statsGrid.innerHTML = "";
        stats.cities.forEach(city => {
            const card = document.createElement("article");
            card.className = "stat-card";
            card.innerHTML = `
                <h3>${city.city}</h3>
                <div class="stat-values">
                    <div class="stat-value">Count<strong>${city.count}</strong></div>
                    <div class="stat-value">Average<strong>${city.average === null ? "--" : `${city.average.toFixed(1)}°C`}</strong></div>
                    <div class="stat-value">Minimum<strong>${city.min === null ? "--" : `${city.min.toFixed(1)}°C`}</strong></div>
                    <div class="stat-value">Maximum<strong>${city.max === null ? "--" : `${city.max.toFixed(1)}°C`}</strong></div>
                    <div class="stat-value">Rain total<strong>${city.rain_total.toFixed(1)}</strong></div>
                    <div class="stat-value">Alerts<strong>${city.alerts}</strong></div>
                    <div class="stat-value">Std deviation<strong>${city.temperature_stddev === null ? "--" : city.temperature_stddev.toFixed(2)}</strong></div>
                    <div class="stat-value">Heat index<strong>${city.heat_index === null ? "--" : `${city.heat_index.toFixed(1)}°C`}</strong></div>
                </div>
            `;
            statsGrid.appendChild(card);
        });

        drawCityCharts();
        document.getElementById("update-time").textContent =
            `Updated ${new Date().toLocaleTimeString()}`;
    } catch (error) {
        document.getElementById("update-time").textContent =
            "Server unavailable";
        console.error(error);
    }
}

function drawChart(canvasId, field, label) {
    const canvas = document.getElementById(canvasId);
    const context = canvas.getContext("2d");
    context.clearRect(0, 0, canvas.width, canvas.height);

    const colors = ["#276ef1", "#15956f", "#d84b5a"];
    const padding = 38;
    const chartWidth = canvas.width - padding * 2;
    const chartHeight = canvas.height - padding * 2;
    let values = [];
    cityNames.forEach(city => {
        history[city].forEach(reading => values.push(reading[field]));
    });

    if (!values.length) {
        context.fillStyle = "#6f7890";
        context.fillText("Waiting for live readings", padding, 140);
        return;
    }

    const minimum = Math.floor(Math.min(...values) - 5);
    const maximum = Math.ceil(Math.max(...values) + 5);

    context.strokeStyle = "#dfe5ef";
    context.fillStyle = "#6f7890";
    context.textAlign = "right";
    context.font = "12px Segoe UI";
    for (let line = 0; line <= 4; line++) {
        const y = padding + chartHeight * line / 4;
        const value = maximum - (maximum - minimum) * line / 4;
        context.beginPath();
        context.moveTo(padding, y);
        context.lineTo(canvas.width - padding, y);
        context.stroke();
        context.fillText(value.toFixed(0), padding - 8, y + 4);
    }

    cityNames.forEach((city, cityIndex) => {
        const readings = history[city];
        if (!readings.length) {
            return;
        }
        context.strokeStyle = colors[cityIndex];
        context.lineWidth = 2.5;
        context.beginPath();
        readings.forEach((reading, index) => {
            const x = padding +
                (readings.length === 1 ? chartWidth / 2 :
                    chartWidth * index / (readings.length - 1));
            const y = padding + chartHeight *
                (1 - (reading[field] - minimum) / (maximum - minimum));
            if (index === 0) {
                context.moveTo(x, y);
            } else {
                context.lineTo(x, y);
            }
        });
        context.stroke();
    });

    context.textAlign = "left";
    context.fillStyle = "#6f7890";
    context.fillText(label, padding, canvas.height - 8);
}

function drawCityCharts() {
    drawChart("temperature-chart", "temp", "Temperature (°C)");
    drawChart("humidity-chart", "humidity", "Humidity (%)");
}

async function runBenchmark() {
    const button = document.getElementById("benchmark-button");
    button.disabled = true;
    button.textContent = "Running...";
    try {
        const benchmark = await fetchJson("/benchmark");
        document.getElementById("benchmark-summary").textContent =
            `${benchmark.source_file || "dataset.csv"} | ${benchmark.record_count} records | Load ${benchmark.load_ms.toFixed(3)} ms | 1 warm-up + ${benchmark.timed_runs || 10} timed runs | Serial average ${benchmark.serial_ms === null ? "--" : benchmark.serial_ms.toFixed(3) + " ms"}`;
        drawBenchmarkChart(benchmark);
        drawBenchmarkSpeedChart(benchmark);
    } catch (error) {
        document.getElementById("benchmark-summary").textContent =
            `Benchmark failed: ${error.message}`;
        console.error(error);
    } finally {
        button.disabled = false;
        button.textContent = "Run Benchmark";
    }
}

function drawBenchmarkChart(benchmark) {
    const canvas = document.getElementById("benchmark-chart");
    const context = canvas.getContext("2d");
    context.clearRect(0, 0, canvas.width, canvas.height);

    const entries = benchmark.threads || [];
    if (!entries.length) {
        context.fillStyle = "#6f7890";
        context.fillText("No benchmark data", 40, 140);
        return;
    }

    const padding = 60;
    const chartWidth = canvas.width - padding * 2;
    const chartHeight = canvas.height - padding * 2;
    const maximum = Math.max(...entries.map(item => item.ms), 1);
    const barWidth = chartWidth / entries.length * 0.58;

    entries.forEach((entry, index) => {
        const x = padding + chartWidth * index / entries.length +
            (chartWidth / entries.length - barWidth) / 2;
        const height = chartHeight * entry.ms / maximum;
        const y = padding + chartHeight - height;
        context.fillStyle = entry.match ? "#276ef1" : "#d84b5a";
        context.fillRect(x, y, barWidth, height);
        context.fillStyle = "#172033";
        context.textAlign = "center";
        context.font = "14px Segoe UI";
        context.fillText(`${entry.threads} thread(s)`, x + barWidth / 2,
            canvas.height - 24);
        context.fillText(`${entry.ms.toFixed(2)} ms`,
            x + barWidth / 2, y - 8);
    });
}

function drawBenchmarkSpeedChart(benchmark) {
    const canvas = document.getElementById("benchmark-speed-chart");
    const context = canvas.getContext("2d");
    context.clearRect(0, 0, canvas.width, canvas.height);

    const entries = benchmark.threads || [];
    if (!entries.length) {
        context.fillStyle = "#6f7890";
        context.fillText("No benchmark data", 40, 140);
        return;
    }

    const padding = 60;
    const chartWidth = canvas.width - padding * 2;
    const chartHeight = canvas.height - padding * 2;
    const maximum = Math.max(
        ...entries.map(item => Math.max(item.speedup || 0,
                                       item.efficiency || 0)),
        1
    );
    const groupWidth = chartWidth / entries.length;
    const barWidth = groupWidth * 0.28;

    entries.forEach((entry, index) => {
        const groupX = padding + groupWidth * index;
        const speedHeight = chartHeight *
            (entry.speedup || 0) / maximum;
        const efficiencyHeight = chartHeight *
            (entry.efficiency || 0) / maximum;
        const speedX = groupX + (groupWidth - barWidth * 2 - 8) / 2;
        const efficiencyX = speedX + barWidth + 8;

        context.fillStyle = "#276ef1";
        context.fillRect(speedX,
            padding + chartHeight - speedHeight,
            barWidth, speedHeight);
        context.fillStyle = "#15956f";
        context.fillRect(efficiencyX,
            padding + chartHeight - efficiencyHeight,
            barWidth, efficiencyHeight);

        context.fillStyle = "#172033";
        context.textAlign = "center";
        context.font = "14px Segoe UI";
        context.fillText(`${entry.threads} thread(s)`,
            groupX + groupWidth / 2,
            canvas.height - 24);
        context.fillText(`${(entry.speedup || 0).toFixed(2)}x`,
            speedX + barWidth / 2,
            padding + chartHeight - speedHeight - 8);
        context.fillText(`${((entry.efficiency || 0) * 100).toFixed(1)}%`,
            efficiencyX + barWidth / 2,
            padding + chartHeight - efficiencyHeight - 8);
    });

    context.textAlign = "left";
    context.fillStyle = "#276ef1";
    context.fillText("Blue: speedup", padding, 18);
    context.fillStyle = "#15956f";
    context.fillText("Green: efficiency", padding + 100, 18);
}

document.getElementById("refresh-button").addEventListener("click",
    refreshDashboard);
document.getElementById("benchmark-button").addEventListener("click",
    runBenchmark);

document.getElementById("city-form").addEventListener("submit",
    async event => {
        event.preventDefault();
        const form = event.currentTarget;
        const message = document.getElementById("city-message");
        const submitButton = form.querySelector("button[type='submit']");
        const cityName = new FormData(form).get("city");
        submitButton.disabled = true;

        try {
            if (!additionalCityNames.has(cityName)) {
                throw new Error("Choose a city from the list.");
            }
            if (additionalCities.has(cityName)) {
                throw new Error(`${cityName} is already in City Overview.`);
            }

            const place = await findPakistaniCity(cityName);
            const city = {
                place,
                reading: null,
                error: "",
                fetching: true,
                nextFetchAt: 0
            };
            additionalCities.set(place.name, city);
            renderAdditionalCities();

            try {
                await fetchAdditionalCityWeather(city);
                message.textContent = `${place.name} added with live weather.`;
                message.className = "city-message";
            } catch (error) {
                city.error = `Weather unavailable: ${error.message}`;
                city.nextFetchAt = Date.now() + additionalCityRetryMs;
                console.error(`Could not fetch ${place.name}:`, error);
                message.textContent = `${place.name} added, but weather is unavailable. Retrying shortly.`;
                message.className = "city-message error";
            } finally {
                city.fetching = false;
                renderAdditionalCities();
            }

            form.reset();
        } catch (error) {
            message.className = "city-message error";
            message.textContent = error.message;
        } finally {
            submitButton.disabled = false;
        }
    });

refreshDashboard();
setInterval(refreshDashboard, 3000);
refreshAdditionalCities();
setInterval(refreshAdditionalCities, 3000);
