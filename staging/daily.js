export function localDay(now = new Date()) {
  const pad = number => String(number).padStart(2, '0');
  return [now.getFullYear(), pad(now.getMonth() + 1), pad(now.getDate())].join('-');
}

export function watchLocalDay(load) {
  let lastDay;
  function check() {
    if (document.hidden) return;
    const day = localDay();
    if (day === lastDay) return;
    lastDay = day;
    void load(day);
  }
  document.addEventListener('visibilitychange', check);
  setInterval(check, 30000);
  check();
}

export function useDisplayMode() {
  document.documentElement.classList.toggle(
    'display-only', new URLSearchParams(location.search).get('view') === 'display');
}
