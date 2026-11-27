import { formatPeak } from './seismograph.js';

const start = -5000;
const peakHold = 5500;
const dateFormat = new Intl.DateTimeFormat('en-US', {
  dateStyle: 'medium', timeStyle: 'short', timeZone: 'America/Los_Angeles',
});

export function createQuakeReplay(setStatus) {
  const controls = document.querySelector('#replay-controls');
  const eventLink = document.querySelector('#replay-event');
  const date = document.querySelector('#replay-date');
  const station = document.querySelector('#replay-station');
  const timeline = document.querySelector('#replay-timeline');
  const offset = document.querySelector('#replay-offset');
  const peak = document.querySelector('#replay-peak');
  const play = document.querySelector('#replay-play');
  const showPeak = document.querySelector('#replay-show-peak');

  let request;
  let recording;
  let records = [];
  let playhead = start;
  let playback = null;
  let resume = false;
  let active = false;

  function timeLabel() {
    const seconds = playhead / 1000;
    const label = seconds > 0 ? '+' + seconds.toFixed(1) : seconds.toFixed(1);
    const text = label + ' s';
    if (offset.value !== text) offset.value = text;
    timeline.value = playhead;
  }

  function pause(resumable = false) {
    playback = null;
    resume = resumable;
    play.textContent = resume ? 'Play from here' : 'Play from start';
  }

  function seekPeak() {
    pause();
    playhead = Math.min(recording.peakAtMs + peakHold, recording.endMs);
    timeLabel();
  }

  function chooseRecording(item) {
    recording = item;
    records = [{ start: item.sampleStartMs, interval: item.intervalMs, values: item.values }];
    timeline.max = item.endMs;
    peak.textContent = `${item.channel} · ${item.distanceKm.toFixed(1)} km from epicenter · ${formatPeak(item.peak)} µm/s peak`;
    peak.title = 'Distance is from the station to the epicenter. The peak is the highest value across this replay.';
    setStatus('Recorded replay · ' + item.code, 'test');
    seekPeak();
  }

  function initialize(event) {
    eventLink.href = event.eventUrl;
    eventLink.textContent = `M${event.magnitude.toFixed(1)} · ${event.location}`;
    date.textContent = dateFormat.format(new Date(event.origin)) + ' Pacific';
    for (const item of event.recordings) {
      station.add(new Option(item.code + ' · ' + item.label, item.code));
    }
    station.addEventListener('change', () => {
      chooseRecording(event.recordings.find(item => item.code === station.value));
    });
    chooseRecording(event.recordings[0]);
  }

  play.addEventListener('click', () => {
    if (!recording) return;
    if (playback) {
      pause(true);
    } else {
      if (!resume) playhead = start;
      playback = { began: performance.now(), from: playhead };
      play.textContent = 'Pause';
      timeLabel();
    }
  });

  showPeak.addEventListener('click', () => {
    if (recording) seekPeak();
  });

  timeline.addEventListener('input', () => {
    pause(true);
    playhead = timeline.valueAsNumber;
    timeLabel();
  });

  return {
    setEnabled(value) {
      if (active === value) return;
      active = value;
      controls.hidden = !active || !recording;
      if (!active) {
        pause();
        return;
      }
      if (recording) {
        setStatus('Recorded replay · ' + recording.code, 'test');
        return;
      }
      setStatus('Loading quake recording', 'waiting');
      request ??= fetch('replays/nc75469611.json')
        .then(response => {
          if (!response.ok) throw new Error('Recording is unavailable');
          return response.json();
        })
        .then(event => {
          if (active) {
            initialize(event);
            controls.hidden = false;
          } else {
            // Allow a new request after switching back from another source.
            request = null;
          }
        })
        .catch(() => {
          request = null;
          if (active) setStatus('Recording unavailable', 'stale');
        });
    },
    frame() {
      if (playback) {
        playhead = Math.min(playback.from + performance.now() - playback.began, recording.endMs);
        if (playhead === recording.endMs) pause();
        timeLabel();
      }
      return { records, end: playhead };
    },
  };
}
