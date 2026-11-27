#pragma once

#include "NativeNet.h"
#include "FrameText.h"
#include <cJSON.h>
#include <memory>
#include <time.h>

extern uint16_t *pixels;

namespace catalog {

using Json = std::unique_ptr<cJSON, decltype(&cJSON_Delete)>;

inline const cJSON *field(const cJSON *obj, const char *key) {
  return cJSON_GetObjectItemCaseSensitive(obj, key);
}

inline const char *value(const cJSON *obj, const char *key) {
  const cJSON *item = field(obj, key);
  return cJSON_IsString(item) ? item->valuestring : "";
}

inline const char *binding(const cJSON *row, const char *name) {
  return value(field(row, name), "value");
}

inline Json getJson(const String &url, size_t limit) {
  String body;
  if (!nativeText(url, body, limit)) return Json(nullptr, cJSON_Delete);
  return Json(cJSON_Parse(body.c_str()), cJSON_Delete);
}

// Encode the query in one pass. Wikidata accepts short GET requests on the public endpoint.
inline String encode(const String &input) {
  static constexpr char hex[] = "0123456789ABCDEF";
  String encoded;
  encoded.reserve(input.length() * 2);
  for (size_t i = 0; i < input.length(); ++i) {
    uint8_t ch = input[i];
    if (isalnum(ch) || ch == '.' || ch == '_' || ch == '-' || ch == '~') encoded += (char)ch;
    else { encoded += '%'; encoded += hex[ch >> 4]; encoded += hex[ch & 15]; }
  }
  return encoded;
}

inline void caption(const String &title, const String &sub) {
  memset(pixels + 240 * 169, 0, 240 * (240 - 169) * sizeof(*pixels));
  int scale = title.length() <= 15 ? 2 : 1;
  drawCenteredLine(title, 177, scale, scale == 2 ? 15 : 30);
  drawCenteredLine(sub, 200, 1, 27);
}

inline bool jpegURL(String url) {
  int query = url.indexOf('?');
  if (query >= 0) url.remove(query);
  url.toLowerCase();
  return url.endsWith(".jpg") || url.endsWith(".jpeg");
}

inline bool validMBID(const String &id) {
  if (id.length() != 36) return false;
  for (int i = 0; i < 36; ++i) {
    if (i == 8 || i == 13 || i == 18 || i == 23) {
      if (id[i] != '-') return false;
    } else if (!isxdigit((unsigned char)id[i])) return false;
  }
  return true;
}

}  // namespace catalog

inline bool runEdits() {
  using namespace catalog;
  // Ask for recent changes and matching page thumbnails together. The changes
  // list gives real event order; the page list provides the image by page ID.
  const String url = "https://en.wikipedia.org/w/api.php?action=query&format=json&formatversion=2"
    "&list=recentchanges&rcnamespace=0&rctype=edit&rcshow=!bot%7C!redirect&rclimit=12&rcprop=title%7Cids%7Ctimestamp"
    "&generator=recentchanges&grcnamespace=0&grctype=edit&grcshow=!bot%7C!redirect&grclimit=12"
    "&prop=pageimages&piprop=thumbnail&pithumbsize=250&pilicense=free&maxage=0&smaxage=0";
  auto result = getJson(url, 28 * 1024);
  const cJSON *query = field(result.get(), "query");
  const cJSON *pages = field(query, "pages");
  const cJSON *changes = field(query, "recentchanges");
  if (!cJSON_IsArray(changes) || !cJSON_IsArray(pages)) {
    Serial.println("EDITS no recent-changes response");
    return false;
  }
  int attempts = 0;
  const cJSON *change = nullptr;
  cJSON_ArrayForEach(change, changes) {
    const cJSON *id = field(change, "pageid");
    if (!cJSON_IsNumber(id)) continue;
    const cJSON *page = nullptr;
    cJSON_ArrayForEach(page, pages) {
      if (cJSON_GetNumberValue(field(page, "pageid")) != id->valuedouble) continue;
      String thumbnail = value(field(page, "thumbnail"), "source");
      if (!(thumbnail.startsWith("https://thumb.wikimedia.org/") || thumbnail.startsWith("https://upload.wikimedia.org/")) ||
          !jpegURL(thumbnail)) continue;
      const char *title = value(page, "title");
      Serial.printf("EDITS revision=%.0f utc=%s title=%s\n", cJSON_GetNumberValue(field(change, "revid")),
                    value(change, "timestamp"), title);
      if (pixels && nativeJpeg(thumbnail)) {
        caption(title, "Latest Wikipedia edit");
        return true;
      }
      if (++attempts >= 3) return false;
    }
  }
  Serial.println("EDITS no supported JPEG for this batch of human article edits");
  return false;
}

inline bool runAlbums() {
  using namespace catalog;
  time_t now = time(nullptr);
  struct tm date{};
  localtime_r(&now, &date);
  int year = date.tm_year + 1900;
  if (year < 2024) { Serial.println("ALBUM clock not synchronized"); return false; }
  // Match exact days in past years. The Wikidata RDF index represents partial
  // dates with day 01, so for those days also check statement precision.
  String q = "SELECT DISTINCT ?albumLabel ?artistLabel ?date ?mbid WHERE { VALUES ?date {";
  q.reserve(4500);
  for (int y = 1950; y < year; ++y) {
    if (date.tm_mon == 1 && date.tm_mday == 29 && (y % 4 || (y % 100 == 0 && y % 400))) continue;
    char stamp[56];
    snprintf(stamp, sizeof(stamp), " \"%04d-%02d-%02dT00:00:00Z\"^^xsd:dateTime", y, date.tm_mon + 1, date.tm_mday);
    q += stamp;
  }
  q += "} VALUES ?type { wd:Q482994 wd:Q208569 wd:Q222910 } "
       "?album wdt:P577 ?date; wdt:P31 ?type; wdt:P436 ?mbid; wdt:P175 ?artist. ";
  if (date.tm_mday == 1) {
    q += "?album p:P577 ?stmt. ?stmt psv:P577 ?v; wikibase:rank ?rank. "
         "FILTER(?rank != wikibase:DeprecatedRank) ?v wikibase:timeValue ?date; wikibase:timePrecision 11. ";
  }
  q += "SERVICE wikibase:label { bd:serviceParam wikibase:language \"en,mul\". } } LIMIT 12";
  auto result = getJson("https://query.wikidata.org/sparql?format=json&query=" + encode(q), 18 * 1024);
  const cJSON *rows = field(field(result.get(), "results"), "bindings");
  const int count = cJSON_GetArraySize(rows);
  if (!count) { Serial.println("ALBUM no anniversary results"); return false; }
  static unsigned nextRow = 0;
  int attempts = 0;
  for (int offset = 0; offset < count; ++offset) {
    int i = (nextRow + offset) % count;
    const cJSON *row = cJSON_GetArrayItem(rows, i);
    String id = binding(row, "mbid");
    String title = binding(row, "albumLabel");
    String artist = binding(row, "artistLabel");
    String release = binding(row, "date");
    if (!validMBID(id) || !title.length() || !artist.length() || release.length() < 10) continue;
    release.remove(10);
    Serial.printf("ALBUM date=%s title=%s artist=%s\n", release.c_str(), title.c_str(), artist.c_str());
    if (pixels && nativeJpeg("https://coverartarchive.org/release-group/" + id + "/front-250")) {
      caption(title, artist + "  " + release.substring(0, 4));
      nextRow = i + 1;
      return true;
    }
    if (++attempts == 3) { nextRow = i + 1; break; }
  }
  Serial.println("ALBUM anniversary metadata received, no supported cover decoded");
  return false;
}
