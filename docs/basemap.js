// Where the maps open until there is something to show: south-west and
// north-east corners of the city of Bend.
window.HOME_VIEW = [[44.01, -121.365], [44.10, -121.265]];

// Adds the street map background. CARTO's Dark Matter needs a key, which the
// server supplies through config.js; without one, use OpenStreetMap, darkened.
window.addBasemap = map => {
  const osm = '&copy; <a href="https://www.openstreetmap.org/copyright">OpenStreetMap</a> contributors';
  const key = window.DRONELOG_CARTO_KEY;
  if (key) {
    // CARTO serves tiles up to zoom 18 with this key; past that, enlarge them.
    const carto = (style, pane, brighten) => {
      const p = map.createPane(pane);
      p.style.zIndex = pane === 'streets' ? 200 : 350;  // both stay under the drones
      p.style.pointerEvents = 'none';
      p.style.filter = `brightness(${brighten})`;
      L.tileLayer('https://basemaps.cartocdn.com/rastertiles/{style}/{z}/{x}/{y}{r}.png?key={key}', {
        style, pane, key: encodeURIComponent(key), maxNativeZoom: 18, maxZoom: 20,
        attribution: osm + ' &copy; <a href="https://carto.com/attributions">CARTO</a>'
      }).addTo(map);
    };
    carto('dark_nolabels', 'streets', 1.5);
    carto('dark_only_labels', 'names', 3);
  } else {
    L.tileLayer('https://tile.openstreetmap.org/{z}/{x}/{y}.png', {
      maxNativeZoom: 19, maxZoom: 20, className: 'darkTiles', attribution: osm
    }).addTo(map);
  }
};
