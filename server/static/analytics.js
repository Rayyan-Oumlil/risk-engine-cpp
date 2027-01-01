// Counts visits with Vercel Web Analytics: the page only, never the query or the hash.
window.va = function () { (window.vaq = window.vaq || []).push(arguments); };
window.va('beforeSend', (event) => {
  const { origin, pathname } = new URL(event.url);
  return { ...event, url: origin + pathname };
});
