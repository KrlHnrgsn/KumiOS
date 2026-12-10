#include "http.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "../config.h"

namespace httpq {
namespace {
struct Job {
  uint32_t token;
  String* method;
  String* url;
  std::string* body;
  std::vector<std::pair<String, String>>* headers;
};
QueueHandle_t s_jobs = nullptr;
QueueHandle_t s_results = nullptr;

esp_http_client_method_t toMethod(const String& m) {
  if (m == "POST") return HTTP_METHOD_POST;
  if (m == "PUT") return HTTP_METHOD_PUT;
  if (m == "PATCH") return HTTP_METHOD_PATCH;
  if (m == "DELETE") return HTTP_METHOD_DELETE;
  return HTTP_METHOD_GET;
}

void finish(Job& j, Result& r) {
  delete j.method;
  delete j.url;
  delete j.body;
  delete j.headers;
  if (xQueueSend(s_results, &r, pdMS_TO_TICKS(1000)) != pdTRUE && r.body) free(r.body);
}

void run(Job& j) {
  Result r = {};
  r.token = j.token;
  esp_http_client_config_t cfg = {};
  cfg.url = j.url->c_str();
  cfg.method = toMethod(*j.method);
  cfg.timeout_ms = 15000;
  cfg.crt_bundle_attach = esp_crt_bundle_attach;
  cfg.disable_auto_redirect = true;
  cfg.buffer_size = 2048;
  cfg.buffer_size_tx = 2048;
  cfg.user_agent = "KumiOS/" KUMIOS_VERSION;
  esp_http_client_handle_t c = esp_http_client_init(&cfg);
  if (!c) {
    strlcpy(r.err, "HTTP-Client nicht verfügbar", sizeof(r.err));
    finish(j, r);
    return;
  }
  for (auto& h : *j.headers) esp_http_client_set_header(c, h.first.c_str(), h.second.c_str());
  esp_err_t e = esp_http_client_open(c, j.body->size());
  if (e != ESP_OK) {
    snprintf(r.err, sizeof(r.err), "Verbindung fehlgeschlagen (%s)", esp_err_to_name(e));
    esp_http_client_cleanup(c);
    finish(j, r);
    return;
  }
  if (!j.body->empty()) {
    int w = esp_http_client_write(c, j.body->data(), j.body->size());
    if (w < 0) {
      strlcpy(r.err, "Senden fehlgeschlagen", sizeof(r.err));
      esp_http_client_cleanup(c);
      finish(j, r);
      return;
    }
  }
  int64_t cl = esp_http_client_fetch_headers(c);
  r.status = esp_http_client_get_status_code(c);
  if (cl > MAX_HTTP_BYTES) {
    strlcpy(r.err, "Antwort größer als 32 KiB", sizeof(r.err));
  } else {
    char* buf = (char*)heap_caps_malloc(MAX_HTTP_BYTES + 1, MALLOC_CAP_SPIRAM);
    size_t got = 0;
    if (!buf) {
      strlcpy(r.err, "kein Speicher", sizeof(r.err));
    } else {
      for (;;) {
        int n = esp_http_client_read(c, buf + got, MAX_HTTP_BYTES - got);
        if (n < 0) {
          strlcpy(r.err, "Lesefehler", sizeof(r.err));
          break;
        }
        if (n == 0) break;
        got += n;
        if (got >= MAX_HTTP_BYTES) {
          // Rest prüfen: wenn noch Daten kommen, ist die Antwort zu groß
          char probe[16];
          if (esp_http_client_read(c, probe, sizeof(probe)) > 0) strlcpy(r.err, "Antwort größer als 32 KiB", sizeof(r.err));
          break;
        }
      }
      if (r.err[0]) {
        free(buf);
      } else {
        buf[got] = 0;
        r.body = buf;
        r.len = got;
      }
    }
  }
  esp_http_client_close(c);
  esp_http_client_cleanup(c);
  finish(j, r);
}

void task(void*) {
  Job j;
  for (;;) {
    if (xQueueReceive(s_jobs, &j, portMAX_DELAY) == pdTRUE) run(j);
  }
}
}  // namespace

void begin() {
  s_jobs = xQueueCreate(8, sizeof(Job));
  s_results = xQueueCreate(8, sizeof(Result));
  xTaskCreatePinnedToCore(task, "http", 10240, nullptr, 3, nullptr, 0);
}

bool enqueue(uint32_t token, const String& method, const String& url, const std::string& body,
             const std::vector<std::pair<String, String>>& headers, String& err) {
  if (!s_jobs) {
    err = "Netzwerk nicht bereit";
    return false;
  }
  Job j = {token, new String(method), new String(url), new std::string(body),
           new std::vector<std::pair<String, String>>(headers)};
  if (xQueueSend(s_jobs, &j, 0) != pdTRUE) {
    delete j.method;
    delete j.url;
    delete j.body;
    delete j.headers;
    err = "zu viele Anfragen gleichzeitig";
    return false;
  }
  return true;
}

bool poll(Result& r) { return s_results && xQueueReceive(s_results, &r, 0) == pdTRUE; }

}  // namespace httpq
