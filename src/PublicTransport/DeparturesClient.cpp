#include "DeparturesClient.h"
#include "DeparturesParser.h"
#include "../Utils/HttpUtils.h"

static constexpr const char *apiUrl = "https://transport.integration.sl.se/v1/sites/";

// Response headers that may tell which limit a 429 comes from and when it lifts
static const char *rateLimitHeaders[] = {
    "Retry-After",
    "X-RateLimit-Limit",
    "X-RateLimit-Remaining",
    "X-RateLimit-Reset",
    "RateLimit-Limit",
    "RateLimit-Remaining",
    "RateLimit-Reset",
};

// Collects the rate limit headers that are present, or for a connection error
// (negative code) the reason the connection failed
static void describeFailure(HTTPClient &http, WiFiClientSecure &client, int httpCode, char *out, size_t outSize)
{
    out[0] = '\0';
    if (httpCode < 0)
    {
        char tlsError[100] = "";
        client.lastError(tlsError, sizeof(tlsError));
        snprintf(out, outSize, "%s%s%s", http.errorToString(httpCode).c_str(), tlsError[0] ? ", TLS: " : "", tlsError);
        return;
    }

    size_t len = 0;
    for (const char *name : rateLimitHeaders)
    {
        if (!http.hasHeader(name) || len >= outSize)
            continue;
        len += snprintf(out + len, outSize - len, "%s%s: %s", len ? ", " : "", name, http.header(name).c_str());
    }
}

bool fetchDepartures(DepartureList &departures, const char *siteId, const char *transportType)
{
    departures.count = 0;
    departures.diagnostics[0] = '\0';

    WiFiClientSecure client;
    HTTPClient http;
    http.useHTTP10(true); // Disable chunked transfer encoding, required when parsing from getStream()
    char requestUrl[256];
    snprintf(requestUrl, sizeof(requestUrl), "%s%s/departures?transport=%s&nocache=%u",
             apiUrl, siteId, transportType, (unsigned int)random(1000, 9999));
    if (!beginHttps(http, client, requestUrl))
    {
        departures.status = DepartureStatus::HttpError;
        departures.httpCode = HTTPC_ERROR_CONNECTION_REFUSED;
        snprintf(departures.errorMessage, sizeof(departures.errorMessage), "Ogiltig URL");
        return false;
    }
    http.collectHeaders(rateLimitHeaders, sizeof(rateLimitHeaders) / sizeof(rateLimitHeaders[0]));
    unsigned long startMs = millis();
    int httpCode = http.GET();
    unsigned long elapsedMs = millis() - startMs;

    if (httpCode != HTTP_CODE_OK)
    {
        describeFailure(http, client, httpCode, departures.diagnostics, sizeof(departures.diagnostics));
        String response = http.getString();
        Serial.printf("Departures request failed after %lu ms: %d %s [%s] %s\n", elapsedMs, httpCode, requestUrl,
                      departures.diagnostics, response.c_str());
        departures.status = DepartureStatus::HttpError;
        departures.httpCode = httpCode;
        parseErrorMessage(response.c_str(), departures.errorMessage, sizeof(departures.errorMessage));
        http.end();
        return false;
    }

    JsonDocument filter;
    buildDeparturesFilter(filter);
    JsonDocument doc;
    DeserializationError error = deserializeJson(doc, http.getStream(), DeserializationOption::Filter(filter));
    http.end();
    if (error)
    {
        Serial.printf("JSON parse error for departures: %s\n", error.c_str());
        departures.status = DepartureStatus::ParseError;
        return false;
    }

    parseDepartures(doc, transportType, departures);
    for (int i = 0; i < departures.count; i++)
    {
        const Departure &d = departures.departures[i];
    }
    return true;
}
