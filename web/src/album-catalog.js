const queryOrigin = 'https://query.wikidata.org/sparql';
const entitiesOrigin = 'https://www.wikidata.org/w/api.php';
const catalogAgent = 'AlbumAnniversary/1.0 (https://live-desk-grid.maxtitov.chatgpt.site/)';
const mbidPattern = /^[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}$/i;
const albumId = row => row.album?.value?.match(/\/entity\/(Q\d+)$/)?.[1];

function calendarDate(date) {
  if (!/^\d{2}-\d{2}$/.test(date || '')) return false;
  const time = new Date('2000-' + date + 'T00:00:00Z');
  return Number.isFinite(time.getTime()) && time.toISOString().slice(5, 10) === date;
}

function datesQuery(date, before) {
  const datedValues = [];
  for (let year = 1950; year < before; year++) {
    if (date === '02-29' && new Date(year + '-' + date + 'T00:00:00Z').getUTCDate() !== 29) continue;
    datedValues.push('"' + year + '-' + date + 'T00:00:00Z"^^xsd:dateTime');
  }

  // Start from exact-day value nodes on January 1. The truthy-date index
  // alone would also match many year-only releases on that day.
  if (date === '01-01') {
    return `
SELECT ?album ?albumLabel ?artistLabel ?date ?mbid ?sitelinks WHERE {
  hint:Query hint:optimizer "None".
  VALUES ?date { ${datedValues.join(' ')} }
  ?value wikibase:timeValue ?date; wikibase:timePrecision ?precision.
  FILTER(?precision = 11)
  ?statement psv:P577 ?value.
  ?album p:P577 ?statement.
  VALUES ?type { wd:Q482994 wd:Q208569 wd:Q222910 }
  ?album wdt:P31 ?type; wdt:P577 ?date.
  OPTIONAL { ?album wdt:P175 ?artist. }
  OPTIONAL { ?album wdt:P436 ?mbid. }
  OPTIONAL { ?album wikibase:sitelinks ?sitelinks. }
  SERVICE wikibase:label { bd:serviceParam wikibase:language "en". }
}
LIMIT 60`;
  }

  return `
SELECT ?album ?albumLabel ?artistLabel ?date ?mbid ?sitelinks WHERE {
  VALUES ?date { ${datedValues.join(' ')} }
  VALUES ?type { wd:Q482994 wd:Q208569 wd:Q222910 }
  ?album wdt:P577 ?date; wdt:P31 ?type.
  OPTIONAL { ?album wikibase:sitelinks ?sitelinks. }
  OPTIONAL { ?album wdt:P175 ?artist. }
  OPTIONAL { ?album wdt:P436 ?mbid. }
  SERVICE wikibase:label { bd:serviceParam wikibase:language "en,mul,ja,fr,es,de,ko,zh". }
}
LIMIT 140`;
}

async function verifyPrecision(rows) {
  const ids = [...new Set(rows.map(albumId).filter(Boolean))];
  const exact = new Set();
  const requests = [];
  for (let i = 0; i < ids.length; i += 50) {
    const url = new URL(entitiesOrigin);
    url.search = new URLSearchParams({
      action: 'wbgetentities', ids: ids.slice(i, i + 50).join('|'), props: 'claims', format: 'json',
    });
    requests.push((async () => {
      const response = await fetch(url, {
        headers: { 'User-Agent': catalogAgent },
        signal: AbortSignal.timeout(9000),
        cf: { cacheEverything: true, cacheTtlByStatus: { '200-299': 43200, '400-599': 0 } },
      });
      if (!response.ok) throw new Error('Wikidata entity lookup returned ' + response.status);
      const data = await response.json();
      if (!data.entities) throw new Error('Wikidata entity lookup missing claims');
      for (const [id, entity] of Object.entries(data.entities)) {
        for (const statement of entity.claims?.P577 ?? []) {
          const release = statement.mainsnak?.datavalue?.value;
          if (statement.rank !== 'deprecated' && release?.precision >= 11 && /^\+\d{4}-/.test(release.time)) {
            exact.add(id + ':' + release.time.slice(1, 11));
          }
        }
      }
    })());
  }
  await Promise.all(requests);
  return rows.filter(row => exact.has(albumId(row) + ':' + row.date?.value?.slice(0, 10)));
}

function selectAlbums(rows, requestedDate, before) {
  const found = new Map();
  for (const row of rows) {
    const id = albumId(row);
    const title = row.albumLabel?.value?.trim();
    const date = row.date?.value?.slice(0, 10);
    const year = Number(date?.slice(0, 4));
    if (!id || !title || title === id || !/^\d{4}-\d{2}-\d{2}$/.test(date || '') ||
        date.slice(5) !== requestedDate || year >= before || year < 1950) continue;

    const artist = row.artistLabel?.value?.trim();
    const mbid = row.mbid?.value;
    const cover = mbidPattern.test(mbid || '') ? 'https://coverartarchive.org/release-group/' + mbid + '/front-250' : null;
    const existing = found.get(id);
    if (existing) {
      if (artist && !/^Q\d+$/.test(artist)) existing.artists.add(artist);
      if (cover) existing.cover ||= cover;
    } else {
      found.set(id, {
        title, date, cover, link: 'https://www.wikidata.org/wiki/' + id,
        sitelinks: Number(row.sitelinks?.value) || 0,
        artists: new Set(artist && !/^Q\d+$/.test(artist) ? [artist] : []),
      });
    }
  }

  const records = Array.from(found.values(), ({ artists, ...record }) => ({
    ...record, artist: [...artists].join(', '),
  })).sort((a, b) => Number(Boolean(b.cover)) - Number(Boolean(a.cover)) || b.sitelinks - a.sitelinks);
  const groups = new Map();
  for (const { sitelinks, ...record } of records) {
    const decade = Math.floor(Number(record.date.slice(0, 4)) / 10);
    if (!groups.has(decade)) groups.set(decade, []);
    groups.get(decade).push(record);
  }

  const diverse = [];
  while (diverse.length < 30 && groups.size) {
    for (const [decade, bucket] of groups) {
      diverse.push(bucket.shift());
      if (!bucket.length) groups.delete(decade);
      if (diverse.length >= 30) break;
    }
  }
  return diverse;
}

async function albumsResponse(search) {
  const date = search.get('date');
  const before = Number(search.get('before'));
  if (!calendarDate(date) || !Number.isInteger(before) || before < 1951 || before > new Date().getUTCFullYear() + 1) {
    return Response.json({ error: 'A calendar day and current year are required.' }, { status: 400 });
  }

  try {
    const url = new URL(queryOrigin);
    url.search = new URLSearchParams({ query: datesQuery(date, before), format: 'json' });
    const result = await fetch(url, {
      headers: { Accept: 'application/sparql-results+json', 'User-Agent': catalogAgent },
      signal: AbortSignal.timeout(13000),
      cf: { cacheEverything: true, cacheTtlByStatus: { '200-299': 43200, '400-599': 0 } },
    });
    if (!result.ok) throw new Error('Wikidata returned ' + result.status);
    const data = await result.json();
    if (!Array.isArray(data.results?.bindings)) throw new Error('Wikidata response missing rows');
    // Partial dates are represented with day 01 in Wikidata's RDF index.
    const needsPrecisionLookup = date.endsWith('-01') && date !== '01-01';
    const rows = needsPrecisionLookup ? await verifyPrecision(data.results.bindings) : data.results.bindings;
    return Response.json({ albums: selectAlbums(rows, date, before) }, {
      headers: { 'Cache-Control': 'public, max-age=1800' },
    });
  } catch {
    return Response.json({ error: 'Album catalog unavailable.' }, {
      status: 503, headers: { 'Cache-Control': 'no-store' },
    });
  }
}

