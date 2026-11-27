#pragma once
// Optional High-profile H.264 decoder. Included by Camera.h after its HLS helpers.
#include <codec_api.h>
#include <esp_heap_caps.h>

namespace pier39 {

struct Box {
  const uint8_t *data;
  size_t length;
};

inline Box childBox(Box parent, const char name[5]) {
  while (parent.length >= 8) {
    const uint32_t length = be32(parent.data);
    if (length < 8 || length > parent.length) break;
    if (!memcmp(parent.data + 4, name, 4)) return {parent.data + 8, length - 8};
    parent.data += length;
    parent.length -= length;
  }
  return {nullptr, 0};
}

inline uint32_t firstSampleSize(Box moof, size_t &offset) {
  const Box traf = childBox(moof, "traf");
  const Box trun = childBox(traf, "trun");
  if (trun.length < 12 || be32(trun.data + 4) == 0) return 0;
  const uint32_t flags = be32(trun.data) & 0xffffff;
  // This feed's trun supplies the data offset and each sample's byte length.
  if ((flags & 0x201) != 0x201) return 0;
  offset = be32(trun.data + 8);
  const size_t field = 12 + ((flags & 0x4) ? 4 : 0) + ((flags & 0x100) ? 4 : 0);
  return field + 4 <= trun.length ? be32(trun.data + field) : 0;
}

inline bool annexBSample(uint8_t *sample, size_t size, bool requireIDR) {
  bool sps = false, pps = false, idr = false;
  size_t offset = 0;
  while (size - offset >= 5) {
    const uint32_t n = be32(sample + offset);
    if (!n || n > size - offset - 4) return false;
    switch (sample[offset + 4] & 31) {
      case 7: sps = true; break;
      case 8: pps = true; break;
      case 5: idr = true; break;
    }
    memcpy(sample + offset, "\x00\x00\x00\x01", 4);
    offset += 4 + n;
  }
  // The current feed repeats parameter sets in each independent sample.
  return offset == size && (!requireIDR || (sps && pps && idr));
}

inline bool paintFrame(uint8_t *planes[3], const SBufferInfo &info) {
  const auto &pic = info.UsrData.sSystemBuffer;
  const bool ok = info.iBufferStatus == 1 && planes[0] && planes[1] && planes[2] &&
                  pic.iWidth >= 240 && pic.iHeight >= 240 && pixels;
  if (ok) {
    // The saved studio crop spans 240/1.35 pixels of its 320-pixel reference width.
    const int span = std::min(pic.iHeight, pic.iWidth * 5 / 9);
    const int left = (pic.iWidth - span) * 26 / 100;
    const int top = (pic.iHeight - span) * 6 / 100;
    for (int y = 0; y < 240; ++y) {
      const int sy = top + span * y / 240;
      for (int x = 0; x < 240; ++x) {
        const int sx = left + span * x / 240;
        const int lum = planes[0][sy * pic.iStride[0] + sx];
        const int chroma = (sy / 2) * pic.iStride[1] + sx / 2;
        const int u = planes[1][chroma] - 128;
        const int v = planes[2][chroma] - 128;
        const auto clamp = [](int c) { return std::min(255, std::max(0, c)); };
        // This feed advertises full-range BT.709.
        const int r = clamp(lum + (403 * v >> 8));
        const int g = clamp(lum - ((48 * u + 120 * v) >> 8));
        const int b = clamp(lum + (475 * u >> 8));
        pixels[y * 240 + x] = ((r & 248) << 8) | ((g & 252) << 3) | (b >> 3);
      }
    }
  }
  return ok;
}

struct Decoder {
  ISVCDecoder *codec = nullptr;
  bool initialized = false;
  unsigned frames = 0;
  unsigned changed = 0;
  uint32_t lastHash = 0;

  ~Decoder() {
    if (initialized) codec->Uninitialize();
    if (codec) WelsDestroyDecoder(codec);
  }
  bool open() {
    if (WelsCreateDecoder(&codec) || !codec) return false;
    SDecodingParam params{};
    params.uiTargetDqLayer = 255;
    params.eEcActiveIdc = ERROR_CON_DISABLE;
    params.sVideoProperty.size = sizeof(params.sVideoProperty);
    params.sVideoProperty.eVideoBsType = VIDEO_BITSTREAM_AVC;
    initialized = codec->Initialize(&params) == 0;
    return initialized;
  }
  bool record(uint8_t *planes[3], const SBufferInfo &info) {
    if (!info.iBufferStatus) return true; // A B-frame stream can buffer early pictures.
    if (!paintFrame(planes, info)) return false;
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < 240 * 240; ++i) hash = (hash ^ pixels[i]) * 16777619u;
    if (frames && hash != lastHash) ++changed;
    ++frames;
    lastHash = hash;
    return true;
  }
  bool push(const uint8_t *sample, int size) {
    SBufferInfo info{};
    uint8_t *planes[3]{};
    const int rc = codec->DecodeFrameNoDelay(sample, size, planes, &info);
    return (rc == dsErrorFree || rc == dsFramePending) && record(planes, info);
  }
  bool finish() {
    int eos = 1;
    codec->SetOption(DECODER_OPTION_END_OF_STREAM, &eos);
    for (int i = 0; i < 18; ++i) {
      SBufferInfo info{};
      uint8_t *planes[3]{};
      const int rc = codec->FlushFrame(planes, &info);
      if (rc != dsErrorFree && rc != dsFramePending) return false;
      if (!info.iBufferStatus) return frames > 0;
      if (!record(planes, info)) return false;
    }
    return false;
  }
};

inline bool renderSegment(const String &name) {
  const size_t freePsram = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
  Serial.printf("CAMERA memory PSRAM=%u biggest internal block=%u\n", unsigned(freePsram),
                unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)));
  if (freePsram < 3 * 1024 * 1024) return false;
  auto http = nativeGet(String(directory) + name, "video/mp4");
  uint8_t hdr[8];
  Serial.printf("CAMERA keyframe segment HTTP=%d\n", http ? http->status : 0);
  if (!http || http->status != 200 || !readExact(*http, hdr, sizeof(hdr)) || memcmp(hdr + 4, "moof", 4)) return false;
  const uint32_t boxSize = be32(hdr);
  if (boxSize < 8 || boxSize > 4096) return false;
  std::unique_ptr<uint8_t[]> moof(new (std::nothrow) uint8_t[boxSize - 8]);
  if (!moof || !readExact(*http, moof.get(), boxSize - 8)) return false;
  size_t offset = 0;
  const uint32_t sampleSize = firstSampleSize({moof.get(), boxSize - 8}, offset);
  if (offset != boxSize + 8 || !sampleSize || sampleSize > 160 * 1024) return false;
  if (!readExact(*http, hdr, sizeof(hdr)) || memcmp(hdr + 4, "mdat", 4) || be32(hdr) < sampleSize + 8) return false;
  std::unique_ptr<uint8_t, decltype(&free)> sample(static_cast<uint8_t *>(heap_caps_malloc(sampleSize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)), free);
  if (!sample || !readExact(*http, sample.get(), sampleSize)) return false;
  http.reset();
  Serial.printf("CAMERA first sample %u bytes\n", unsigned(sampleSize));
  Decoder decoder;
  return annexBSample(sample.get(), sampleSize, true) && decoder.open() &&
         decoder.push(sample.get(), sampleSize) && decoder.finish();
}
// The live High-profile rendition uses non-reference B pictures between P
// pictures. Its B prediction scratch picture exceeds the S3 decoder budget.
// Keep I/P references so the following P picture still has its dependencies.
inline int referenceSample(const uint8_t *bytes, size_t size) {
  bool reference = false;
  for (size_t offset = 0; offset < size;) {
    if (size - offset < 5) return -1;
    const uint32_t n = be32(bytes + offset);
    if (!n || n > size - offset - 4) return -1;
    const uint8_t *nal = bytes + offset + 4;
    const unsigned type = nal[0] & 31;
    if ((type == 1 || type == 5) && (nal[0] & 0x60)) {
      // Read just first_mb_in_slice and slice_type from the RBSP prefix.
      uint8_t prefix[12]{};
      unsigned count = 0, zeros = 0;
      for (size_t i = 1; i < n && count < sizeof(prefix); ++i) {
        if (zeros == 2 && nal[i] == 3) { zeros = 0; continue; }
        prefix[count++] = nal[i];
        zeros = nal[i] == 0 ? zeros + 1 : 0;
      }
      unsigned bit = 0;
      const auto next = [&]() -> int {
        if (bit >= count * 8) return -1;
        const unsigned current = bit++;
        return (prefix[current / 8] >> (7 - current % 8)) & 1;
      };
      const auto ue = [&]() -> int {
        unsigned leading = 0;
        int b;
        while ((b = next()) == 0 && leading < 16) ++leading;
        if (b != 1 || leading >= 16) return -1;
        int value = 1;
        for (unsigned i = 0; i < leading; ++i) {
          if ((b = next()) < 0) return -1;
          value = value * 2 + b;
        }
        return value - 1;
      };
      if (ue() < 0) return -1;
      const int slice = ue();
      if (slice < 0 || slice > 9 || (slice % 5 != 0 && slice % 5 != 2)) return -1;
      reference = true;
    }
    offset += 4 + n;
  }
  return reference ? 1 : 0;
}

// Decode up to twelve reference pictures from one live segment. Read all
// bytes before timing decode so the serial report separates network time.
inline bool burst(const String &name, uint32_t started) {
  constexpr size_t maxSegment = 512 * 1024;
  constexpr unsigned sampleLimit = 12;
  if (heap_caps_get_free_size(MALLOC_CAP_SPIRAM) < 4 * 1024 * 1024) return false;
  auto http = nativeGet(String(directory) + name, "video/mp4");
  Serial.printf("CAMERA motion segment HTTP=%d\n", http ? http->status : 0);
  if (!http || http->status != 200 || http->length > int64_t(maxSegment)) return false;
  const size_t capacity = http->length > 0 ? size_t(http->length) : maxSegment;
  std::unique_ptr<uint8_t, decltype(&free)> bytes(static_cast<uint8_t *>(
      heap_caps_malloc(capacity, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)), free);
  if (!bytes) return false;
  size_t used = 0;
  while (used < capacity) {
    const int count = http->read(bytes.get() + used, std::min<size_t>(8192, capacity - used));
    if (count < 0) return false;
    if (!count) break;
    used += count;
  }
  if (http->length > 0 && int64_t(used) != http->length) return false;
  http.reset();
  Serial.printf("CAMERA motion downloaded %u bytes in %lu ms\n", unsigned(used), (unsigned long)(millis() - started));

  Decoder decoder;
  const uint32_t decodeAt = millis();
  if (!decoder.open()) return false;
  unsigned input = 0, scanned = 0;
  size_t pos = 0;
  while (pos + 16 < used && input < sampleLimit) {
    const uint8_t *head = bytes.get() + pos;
    const uint32_t moofSize = be32(head);
    if (memcmp(head + 4, "moof", 4) || moofSize < 8 || moofSize > used - pos - 8) return false;
    const Box moof{head + 8, moofSize - 8};
    const Box trun = childBox(childBox(moof, "traf"), "trun");
    size_t offset = 0;
    if (!firstSampleSize(moof, offset) || offset != moofSize + 8) return false;
    const uint32_t flags = be32(trun.data) & 0xffffff;
    const uint32_t entries = be32(trun.data + 4);
    size_t field = 12 + ((flags & 4) ? 4 : 0) + ((flags & 0x100) ? 4 : 0);
    const size_t stride = 4 + ((flags & 0x100) ? 4 : 0) + ((flags & 0x400) ? 4 : 0) + ((flags & 0x800) ? 4 : 0);
    const uint32_t mdatSize = be32(head + moofSize);
    if (memcmp(head + moofSize + 4, "mdat", 4) || mdatSize < 8 || mdatSize > used - pos - moofSize) return false;
    const size_t end = pos + moofSize + mdatSize;
    size_t sample = pos + offset;
    for (unsigned i = 0; i < entries && input < sampleLimit; ++i, field += stride) {
      if (field + 4 > trun.length) return false;
      const uint32_t length = be32(trun.data + field);
      if (!length || length > end - sample) return false;
      const int reference = referenceSample(bytes.get() + sample, length);
      if (reference < 0) return false;
      if (reference) {
        if (!annexBSample(bytes.get() + sample, length, !input) ||
            !decoder.push(bytes.get() + sample, length)) return false;
        ++input;
      }
      ++scanned;
      sample += length;
      delay(1);
    }
    pos = end;
  }
  if (input < 2 || !decoder.finish()) return false;
  const uint32_t now = millis();
  const uint32_t decodeMs = std::max<uint32_t>(1, now - decodeAt);
  const uint32_t totalMs = std::max<uint32_t>(1, now - started);
  Serial.printf("MOTION %s scanned=%u reference_input=%u frames=%u changed_transitions=%u last_hash=%08lx "
                "decode_render_ms=%lu total_ms=%lu decode_render_fps=%.2f end_to_end_fps=%.2f\n",
                name.c_str(), scanned, input, decoder.frames, decoder.changed, (unsigned long)decoder.lastHash,
                (unsigned long)decodeMs, (unsigned long)totalMs, decoder.frames * 1000.0f / decodeMs,
                decoder.frames * 1000.0f / totalMs);
  return decoder.frames == input && decoder.changed > 0;
}
} // namespace pier39
