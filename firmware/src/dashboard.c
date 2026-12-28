#include <errno.h>
#include <stdio.h>
#include <zephyr/kernel.h>
#include <zephyr/net/http/service.h>

#include "bench_inputs.h"

/* Serve the read-only UI from flash. Poll again only after the previous
 * request finishes, and clear stale readings when the board disconnects. */
static const uint8_t page[] =
    "<!doctype html><html lang=en><meta charset=utf-8>"
    "<meta name=viewport content='width=device-width,initial-scale=1'>"
    "<title>BatchFDM Bench</title>"
    "<style>body{font:1rem system-ui;margin:2rem auto;padding:0 1rem;max-width:36rem}"
    "dt{font-weight:bold}dd{margin:0 0 1rem}</style>"
    "<h1>BatchFDM Bench</h1><p id=connection role=status>Connecting</p>"
    "<dl><dt>Uptime</dt><dd id=uptime>&mdash;</dd>"
    "<dt>Endstops (X / Y / Z)</dt><dd id=limits>&mdash;</dd>"
    "<dt>Thermistor ADC (bed / hotend)</dt><dd id=adc>&mdash;</dd></dl>"
    "<script>"
    "const show=(id,value)=>document.getElementById(id).textContent=value;"
    "const limit=v=>v<0?'Input error':v===0?'Closed':'Open';"
    "const raw=v=>v<0?'ADC error':v;"
    "async function refresh(){try{"
    "const r=await fetch('/api/status',{cache:'no-store',signal:AbortSignal.timeout(3000)});"
    "if(!r.ok)throw Error(r.status);"
    "const readings=await r.json();"
    "show('connection','Connected');"
    "show('uptime',readings.uptime_s+' s');"
    "show('limits',readings.limits.map(limit).join(' / '));"
    "show('adc',readings.adc.map(raw).join(' / '));"
    "}catch{show('connection','Disconnected');"
    "for(const id of ['uptime','limits','adc'])show(id,'Unavailable');"
    "}finally{setTimeout(refresh,2000);}}refresh();</script>";

static int status_handler(struct http_client_ctx *client, enum http_data_status status,
                          const struct http_request_ctx *request,
                          struct http_response_ctx *response, void *user_data)
{
    static uint8_t body[160];

    if (status != HTTP_SERVER_DATA_FINAL) {
        return 0;
    }

    int length = snprintf((char *)body, sizeof(body),
                          "{\"uptime_s\":%llu,\"limits\":[%d,%d,%d],\"adc\":[%d,%d]}",
                          (unsigned long long)(k_uptime_get() / 1000),
                          bench_read_limit(BENCH_LIMIT_X), bench_read_limit(BENCH_LIMIT_Y),
                          bench_read_limit(BENCH_LIMIT_Z),
                          bench_read_adc(BENCH_BED), bench_read_adc(BENCH_HOTEND));

    if (length < 0 || (size_t)length >= sizeof(body)) {
        return -EIO;
    }
    response->body = body;
    response->body_len = length;
    response->final_chunk = true;
    return 0;
}

static struct http_resource_detail_static index_resource = {
    .common = {
        .type = HTTP_RESOURCE_TYPE_STATIC,
        .bitmask_of_supported_http_methods = BIT(HTTP_GET),
        .content_type = "text/html",
    },
    .static_data = page,
    .static_data_len = sizeof(page) - 1,
};

static struct http_resource_detail_dynamic api_resource = {
    .common = {
        .type = HTTP_RESOURCE_TYPE_DYNAMIC,
        .bitmask_of_supported_http_methods = BIT(HTTP_GET),
        .content_type = "application/json",
    },
    .cb = status_handler,
};

static uint16_t port = 8080;
HTTP_SERVICE_DEFINE(bench_http, NULL, &port, 2, 4, NULL, NULL, NULL);
HTTP_RESOURCE_DEFINE(bench_index, bench_http, "/", &index_resource);
HTTP_RESOURCE_DEFINE(bench_status, bench_http, "/api/status", &api_resource);
