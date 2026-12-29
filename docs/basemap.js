// Where the maps open until there is something to show: south-west and
// north-east corners of the city of Bend.
window.HOME_VIEW = [[44.01, -121.365], [44.10, -121.265]];

// Adds the street map background. CARTO's Dark Matter needs a key, which the
// server supplies through config.js; without one, use OpenStreetMap, darkened.
window.addBasemap = map => {
  const osm = '&copy; <a href="https://www.openstreetmap.org/copyright">OpenStreetMap</a> contributors';
  const key = window.DRONELOG_CARTO_KEY;
  if (key) {
    L.tileLayer('https://basemaps.cartocdn.com/rastertiles/dark_all/{z}/{x}/{y}{r}.png?key={key}', {
      key: encodeURIComponent(key), maxZoom: 20,
      attribution: osm + ' &copy; <a href="https://carto.com/attributions">CARTO</a>'
    }).addTo(map);
  } else {
    L.tileLayer('https://tile.openstreetmap.org/{z}/{x}/{y}.png', {
      maxNativeZoom: 19, maxZoom: 20, className: 'darkTiles', attribution: osm
    }).addTo(map);
  }
};
