# Web Tuner Staging

Local preview for the 240 × 240 Seeed Round Display. The seismograph and Pier 39 camera scenes come from the Live Desk project. It uses the bundled SeedLink/miniSEED decoder to read vertical ground motion from BK.MCCM.00.HHZ via EarthScope and displays the approximate 20-second peak in µm/s. Waveform gain changes the drawing only.

```sh
cd staging
python3 -m http.server 8805 --bind 127.0.0.1
```

Open <http://127.0.0.1:8805/>. In **Seismograph**, adjust the waveform placement, size, gain, and thickness, the peak number placement and size, and the four display colors. The readout uses one decimal place. **Test signal** gives you a fixed waveform for comparing layouts. The browser saves your settings locally. **Export layout** downloads the settings as JSON.

In **Sea lions**, drag the circular preview or use the pan and zoom sliders. Import an existing Display-only link or three comma-separated crop values, then choose **Save as default** to make **Reset crop** return to that framing. The **Display only** link shares the current crop.

[Seismograph display-only view](http://127.0.0.1:8805/?view=display) renders the same circular crop into a 240 × 240 canvas. Both views use the same browser origin and saved layout. For the first hardware test, the Mac can feed this canvas through the same kind of RGB565 relay used for Pier 39. A compact stream of decoded samples with drawing on the XIAO is an alternative if frame bandwidth becomes a constraint.

[Berkeley MCCM station](https://seismo.berkeley.edu/station_book/mccm.html) · [EarthScope SeedLink](https://docs.earthscope.org/service/seedlink)

## Recorded quake

The [Livermore quake replay](http://127.0.0.1:8805/?replay=nc75469611) uses the M2.1 event of November 26, 2026 at 7:10 a.m. Pacific. As of the catalog check, it was the latest USGS earthquake within 100 km of San Francisco. The replay opens paused at peak. Play it at recorded speed, scrub relative to the origin time, or switch between nearby WENL and the dial's live MCCM station.

The bottom number is the highest absolute vertical ground velocity in the visible 20-second window, expressed in µm/s. It is an approximate station measurement, computed from the 100 Hz miniSEED samples using the same four-second baseline filter and station sensitivity as the live display. The sample data and waveform URLs are in `replays/nc75469611.json`. WENL reached 43.5 µm/s in this clip. MCCM reached 2.9 µm/s across its replay window, which includes background motion. The USGS magnitude describes the source of the earthquake.

[USGS event nc75469611](https://earthquake.usgs.gov/earthquakes/eventpage/nc75469611/executive) · [NCEDC recorded waveform service](https://service.ncedc.org/fdsnws/dataselect/help/index.html)
