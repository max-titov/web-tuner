const url = 'wss://rtserve.earthscope.org/seedlink';
const micrometersPerCount = 1e6 / 2.51658e9; // BK.MCCM.00.HHZ sensitivity at 1 Hz.
export const windowMs = 20000;
export const delayMs = 6500;
const historyMs = windowMs + delayMs + 5000;

export function createSeedLink(onStatus) {
  const records = [];
  let active;
  let enabled = false;
  let retry;
  let lastSample = 0;
  let baseline = 0;

  function report() {
    const age = Date.now() - lastSample;
    if (lastSample && age < 15000 && active) onStatus('MCCM live', 'live');
    else if (lastSample) onStatus(`MCCM · ${Math.max(0, Math.round(age / 1000))} s behind`, 'stale');
    else onStatus(active ? 'Waiting for MCCM' : 'Reconnecting to MCCM', 'waiting');
  }

  function accept(packet) {
    try {
      const record = packet.asMiniseed();
      if (!record) return;
      const { startTime, endTime, sampleRate } = record.header;
      const start = startTime.toMillis();
      const end = endTime.toMillis();
      if (!Number.isFinite(start) || !Number.isFinite(end) || !(sampleRate > 0) || end <= lastSample) return;

      const raw = record.decompress();
      const interval = 1000 / sampleRate;
      const first = Math.max(0, Math.floor((lastSample - start) / interval) + 1);
      if (first >= raw.length) return;

      const values = new Float32Array(raw.length - first);
      if (!lastSample || start - lastSample > 1500) baseline = raw[first];
      const weight = 1 - Math.exp(-1 / (sampleRate * 4));
      for (let i = first; i < raw.length; i++) {
        baseline += (raw[i] - baseline) * weight;
        values[i - first] = (raw[i] - baseline) * micrometersPerCount;
      }

      records.push({ start: start + first * interval, end, interval, values });
      lastSample = end;
      while (records.length > 1 && records[0].end < lastSample - historyMs) records.shift();
      report();
    } catch {
      // Keep the most recent valid observations when a record fails to decode.
    }
  }

  function connect() {
    if (!enabled || active) return;
    const disconnect = () => {
      if (active !== client) return;
      active = null;
      client.close();
      retry = setTimeout(connect, 4000);
      report();
    };
    const since = new Date(Date.now() - historyMs).toISOString();
    const client = new window.LiveDeskSeedLink.SeedlinkConnection(url, [
      'STATION BK_MCCM',
      'SELECT 00_H_H_Z',
      'DATA ALL ' + since,
    ], packet => {
      if (active === client) accept(packet);
    }, disconnect);

    client.agent = 'WebTunerStaging';
    client.agentVersion = '1.0';
    client.setOnClose(disconnect);
    active = client;
    Promise.resolve(client.connect()).catch(disconnect);
    report();
  }

  return {
    records,
    setEnabled(value) {
      enabled = value;
      if (enabled) {
        connect();
      } else {
        clearTimeout(retry);
        const closing = active;
        active = null;
        closing?.close();
      }
    },
    report,
  };
}
