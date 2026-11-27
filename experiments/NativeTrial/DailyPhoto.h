#pragma once
#include "NativeNet.h"
#include "cJSON.h"
#include <time.h>

inline bool runPhoto() {
  time_t now = time(nullptr);
  struct tm local{};
  localtime_r(&now, &local);
  char day[11];
  strftime(day, sizeof(day), "%Y-%m-%d", &local);
  String body;
  String url = String("https://commons.wikimedia.org/w/api.php?action=query&format=json&formatversion=2&generator=images&titles=Template:Potd/") +
               day + "&prop=imageinfo&iiprop=url&iiurlwidth=330";
  if (!nativeText(url, body, 24576)) return false;
  String thumbnail, title;
  cJSON *doc = cJSON_Parse(body.c_str());
  if (doc) {
    auto pages = cJSON_GetObjectItem(cJSON_GetObjectItem(doc, "query"), "pages");
    auto page = cJSON_GetArrayItem(pages, 0);
    auto info = cJSON_GetArrayItem(cJSON_GetObjectItem(page, "imageinfo"), 0);
    const char *src = cJSON_GetStringValue(cJSON_GetObjectItem(info, "thumburl"));
    const char *name = cJSON_GetStringValue(cJSON_GetObjectItem(page, "title"));
    if (src) thumbnail = src;
    if (name) title = name;
    cJSON_Delete(doc);
  }
  body = "";
  Serial.printf("PHOTO %s %s\n", day, title.c_str());
  return (thumbnail.startsWith("https://upload.wikimedia.org/") || thumbnail.startsWith("https://thumb.wikimedia.org/")) &&
         nativeJpeg(thumbnail);
}
