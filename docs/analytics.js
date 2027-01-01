// Counts visits in Matomo when the server supplies its address and site number
// through config.js; otherwise does nothing. Sets no cookies. It reports the
// page visited, never the contents of log files opened on logs.html.
(() => {
  const url = window.DRONELOG_MATOMO_URL, site = window.DRONELOG_MATOMO_SITE_ID;
  if (!url || !site) return;
  const base = url.replace(/\/*$/, '/');
  window._paq = [
    ['disableCookies'],
    ['setTrackerUrl', base + 'matomo.php'],
    ['setSiteId', site],
    ['trackPageView'],
    ['enableLinkTracking']
  ];
  const s = document.createElement('script');
  s.async = true;
  s.src = base + 'matomo.js';
  document.head.appendChild(s);
})();
