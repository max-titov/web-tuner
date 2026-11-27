import { windowMs } from './seedlink.js';

export const layoutFields = [
  { group: 'wave', key: 'waveX', label: 'Horizontal', min: -35, max: 35, initial: 0 },
  { group: 'wave', key: 'waveY', label: 'Vertical', min: 66, max: 144, initial: 120 },
  { group: 'wave', key: 'waveWidth', label: 'Width', min: 110, max: 240, initial: 224 },
  { group: 'wave', key: 'waveHeight', label: 'Height', min: 55, max: 155, initial: 126 },
  { group: 'wave', key: 'waveGain', label: 'Gain', min: 0.5, max: 16, step: 0.5, initial: 1, suffix: '×' },
  { group: 'wave', key: 'waveStroke', label: 'Thickness', min: 0.5, max: 7, step: 0.25, initial: 2.5 },
  { group: 'peak', key: 'peakY', label: 'Vertical', min: 130, max: 217, initial: 210 },
  { group: 'peak', key: 'peakSize', label: 'Size', min: 14, max: 42, initial: 27 },
];

export const colorFields = [
  { key: 'traceColor', label: 'Trace', initial: '#adf0cc' },
  { key: 'gridColor', label: 'Bars', initial: '#517364' },
  { key: 'peakColor', label: 'Number', initial: '#adf0cc' },
  { key: 'backgroundColor', label: 'Background', initial: '#101d17' },
];

export function normalizeLayout(candidate) {
  return Object.fromEntries([
    ...layoutFields.map(({ key, min, max, initial }) => [
      key, Number.isFinite(candidate?.[key]) ? Math.min(max, Math.max(min, candidate[key])) : initial,
    ]),
    ...colorFields.map(({ key, initial }) => [
      key, /^#[0-9a-f]{6}$/i.test(candidate?.[key]) ? candidate[key] : initial,
    ]),
  ]);
}

const testInterval = 20;
const testValues = Float32Array.from({ length: windowMs / testInterval + 1 }, (_, i) => {
  const seconds = i * testInterval / 1000;
  const pulse = Math.exp(-((seconds - 10.6) ** 2) / 4);
  const signal = .35 * Math.sin(seconds * 4) + .25 * Math.sin(seconds * 11);
  return signal + pulse * (3.8 * Math.sin(seconds * 18) + 2.2 * Math.sin(seconds * 31));
});
export const testSignal = [{ start: 0, interval: testInterval, values: testValues }];

function amplitudeY(speed, center, height) {
  const limit = 1000;
  const linearThreshold = 2;
  const magnitude = Math.min(Math.abs(speed), limit) / linearThreshold;
  const scale = 1 + Math.log10(limit / linearThreshold);
  const level = magnitude <= 1 ? magnitude : 1 + Math.log10(magnitude);
  return center - Math.sign(speed) * level / scale * height / 2;
}

export function formatPeak(peak) {
  return Number.isFinite(peak) ? peak.toFixed(1) : '—';
}

export function renderSeismograph(draw, layout, records, end) {
  const begin = end - windowMs;
  const left = (240 - layout.waveWidth) / 2 + layout.waveX;
  const center = layout.waveY;
  const height = layout.waveHeight;

  draw.fillStyle = '#000';
  draw.fillRect(0, 0, 240, 240);
  draw.save();
  draw.beginPath();
  draw.arc(120, 120, 120, 0, Math.PI * 2);
  draw.clip();
  draw.fillStyle = layout.backgroundColor;
  draw.fillRect(0, 0, 240, 240);

  draw.lineWidth = 1;
  draw.strokeStyle = layout.gridColor;
  for (let y = center % 25; y < 240; y += 25) {
    const row = Math.floor(y) + .5;
    draw.globalAlpha = y === center ? 1 : .55;
    draw.beginPath();
    draw.moveTo(0, row);
    draw.lineTo(240, row);
    draw.stroke();
  }
  draw.globalAlpha = 1;

  let previous = null;
  let peak = -Infinity;
  draw.beginPath();
  for (const { start, interval, values } of records) {
    const first = Math.max(0, Math.ceil((begin - start) / interval));
    const last = Math.min(values.length - 1, Math.floor((end - start) / interval));
    for (let i = first; i <= last; i++) {
      const time = start + i * interval;
      const speed = values[i];
      peak = Math.max(peak, Math.abs(speed));
      const x = left + (time - begin) / windowMs * layout.waveWidth;
      const y = amplitudeY(speed * layout.waveGain, center, height);
      if (previous === null || time - previous > 2.5 * interval) draw.moveTo(x, y);
      else draw.lineTo(x, y);
      previous = time;
    }
  }

  draw.strokeStyle = layout.traceColor;
  draw.lineWidth = layout.waveStroke;
  draw.lineJoin = 'round';
  draw.lineCap = 'round';
  draw.stroke();

  const text = formatPeak(peak);
  draw.font = `600 ${layout.peakSize}px ui-monospace, Menlo, monospace`;
  draw.textAlign = 'center';
  draw.textBaseline = 'middle';
  draw.fillStyle = layout.peakColor;
  // Limit the text to the available chord in the circle at its tallest edge.
  const distance = Math.min(118, Math.abs(layout.peakY - 120) + layout.peakSize / 2);
  const width = 2 * Math.sqrt(120 ** 2 - distance ** 2) - 10;
  draw.strokeStyle = layout.backgroundColor;
  draw.lineWidth = 4;
  draw.strokeText(text, 120, layout.peakY, width);
  draw.fillText(text, 120, layout.peakY, width);
  draw.restore();
}
