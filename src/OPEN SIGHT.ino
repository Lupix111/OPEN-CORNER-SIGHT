#include "esp_camera.h"
#include <WiFi.h>
#include "esp_http_server.h"

//CONFIGURAZIONE 
//rete WiFi creata dall'ESP32 (access point)
const char *ap_ssid     = "ESP32-CAM";
const char *ap_password = "12345678";   //minimo 8 caratteri, oppure "" per rete aperta

#define PWDN_GPIO_NUM     32
#define RESET_GPIO_NUM    -1
#define XCLK_GPIO_NUM      0
#define SIOD_GPIO_NUM     26
#define SIOC_GPIO_NUM     27
#define Y9_GPIO_NUM       35
#define Y8_GPIO_NUM       34
#define Y7_GPIO_NUM       39
#define Y6_GPIO_NUM       36
#define Y5_GPIO_NUM       21
#define Y4_GPIO_NUM       19
#define Y3_GPIO_NUM       18
#define Y2_GPIO_NUM        5
#define VSYNC_GPIO_NUM    25
#define HREF_GPIO_NUM     23
#define PCLK_GPIO_NUM     22

//PAGINA HTML 
//il punto rosso e' un semplice div sovrapposto, lo disegna il browser
static const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>ESP32-CAM</title>
<style>
  html, body { margin:0; height:100%; background:#000; }
  body { display:flex; align-items:center; justify-content:center; }
  #wrap { position:relative; display:inline-block; line-height:0; }
  #stream { max-width:100vw; max-height:100vh; }
  #dot {
    position:absolute; top:50%; left:50%;
    width:12px; height:12px; margin:-6px 0 0 -6px;
    background:red; border-radius:50%;
    pointer-events:none;
  }
</style>
</head>
<body>
  <div id="wrap">
    <img id="stream" alt="stream">
    <div id="dot"></div>
  </div>
<script>
  // lo stream gira sulla porta 81, sullo stesso IP della pagina
  document.getElementById('stream').src =
    location.protocol + '//' + location.hostname + ':81/stream';
</script>
</body>
</html>
)rawliteral";

//STREAM MJPEG
#define PART_BOUNDARY "123456789000000000000987654321"
static const char *STREAM_CONTENT_TYPE = "multipart/x-mixed-replace;boundary=" PART_BOUNDARY;
static const char *STREAM_BOUNDARY     = "\r\n--" PART_BOUNDARY "\r\n";
static const char *STREAM_PART         = "Content-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n";

httpd_handle_t page_httpd   = NULL;
httpd_handle_t stream_httpd = NULL;

static esp_err_t index_handler(httpd_req_t *req) {
  httpd_resp_set_type(req, "text/html");
  return httpd_resp_send(req, INDEX_HTML, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t stream_handler(httpd_req_t *req) {
  esp_err_t res = httpd_resp_set_type(req, STREAM_CONTENT_TYPE);
  if (res != ESP_OK) return res;
  httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");

  char part_buf[64];

  while (true) {
    camera_fb_t *fb = esp_camera_fb_get();
    if (!fb) {
      res = ESP_FAIL;
    } else {
      size_t hlen = snprintf(part_buf, sizeof(part_buf), STREAM_PART, fb->len);
      res = httpd_resp_send_chunk(req, STREAM_BOUNDARY, strlen(STREAM_BOUNDARY));
      if (res == ESP_OK) res = httpd_resp_send_chunk(req, part_buf, hlen);
      if (res == ESP_OK) res = httpd_resp_send_chunk(req, (const char *)fb->buf, fb->len);
      esp_camera_fb_return(fb);
    }
    if (res != ESP_OK) break;  //client disconnesso
  }
  return res;
}

void startServers() {
  httpd_config_t config = HTTPD_DEFAULT_CONFIG();

  //server pagina (porta 80)
  config.server_port = 80;
  httpd_uri_t index_uri = { "/", HTTP_GET, index_handler, NULL };
  if (httpd_start(&page_httpd, &config) == ESP_OK) {
    httpd_register_uri_handler(page_httpd, &index_uri);
  }

  //server stream (porta 81) separato perchè lo stream blocca il suo thread
  config.server_port = 81;
  config.ctrl_port  += 1;
  httpd_uri_t stream_uri = { "/stream", HTTP_GET, stream_handler, NULL };
  if (httpd_start(&stream_httpd, &config) == ESP_OK) {
    httpd_register_uri_handler(stream_httpd, &stream_uri);
  }
}

void setup() {
  Serial.begin(115200);

  camera_config_t config;
  config.ledc_channel = LEDC_CHANNEL_0;
  config.ledc_timer   = LEDC_TIMER_0;
  config.pin_d0 = Y2_GPIO_NUM;
  config.pin_d1 = Y3_GPIO_NUM;
  config.pin_d2 = Y4_GPIO_NUM;
  config.pin_d3 = Y5_GPIO_NUM;
  config.pin_d4 = Y6_GPIO_NUM;
  config.pin_d5 = Y7_GPIO_NUM;
  config.pin_d6 = Y8_GPIO_NUM;
  config.pin_d7 = Y9_GPIO_NUM;
  config.pin_xclk     = XCLK_GPIO_NUM;
  config.pin_pclk     = PCLK_GPIO_NUM;
  config.pin_vsync    = VSYNC_GPIO_NUM;
  config.pin_href     = HREF_GPIO_NUM;
  config.pin_sccb_sda = SIOD_GPIO_NUM;
  config.pin_sccb_scl = SIOC_GPIO_NUM;
  config.pin_pwdn     = PWDN_GPIO_NUM;
  config.pin_reset    = RESET_GPIO_NUM;
  config.xclk_freq_hz = 20000000;
  config.pixel_format = PIXFORMAT_JPEG;

  if (psramFound()) {
    config.frame_size   = FRAMESIZE_VGA;   //cambia qui la risoluzione
    config.jpeg_quality = 12;              //0-63, piu' basso = migliore qualità
    config.fb_count     = 2;
    config.fb_location  = CAMERA_FB_IN_PSRAM;
    config.grab_mode    = CAMERA_GRAB_LATEST;
  } else {
    config.frame_size   = FRAMESIZE_QVGA;
    config.jpeg_quality = 12;
    config.fb_count     = 1;
    config.fb_location  = CAMERA_FB_IN_DRAM;
    config.grab_mode    = CAMERA_GRAB_WHEN_EMPTY;
  }

  esp_err_t err = esp_camera_init(&config);
  if (err != ESP_OK) {
    Serial.printf("Errore init camera: 0x%x\n", err);
    return;
  }

  //ESP32 crea la sua rete WiFi e il cell si collega a questa
  WiFi.mode(WIFI_AP);
  WiFi.softAP(ap_ssid, ap_password, 1, 0, 1);  //canale 1, SSID visibile, max 1 client
  WiFi.setSleep(false);  //meno latenza e più fps
  delay(500);

  startServers();

  Serial.print("rete WiFi: ");
  Serial.println(ap_ssid);
  Serial.print("apri nel browser: http://");
  Serial.println(WiFi.softAPIP());  //di default 192.168.4.1
}

void loop() {
  delay(10000);  