import { albumsResponse } from './album-catalog.js';

const tideBase = 'https://api.tidesandcurrents.noaa.gov/api/prod/datagetter';
const sf = {lat:37.7749,lon:-122.4194};
const agent = 'WebTuner/1.0 (https://github.com/max-titov/web-tuner)';
const pacific = new Intl.DateTimeFormat('sv-SE',{timeZone:'America/Los_Angeles',year:'numeric',month:'2-digit',day:'2-digit'});
const offsetFormat = new Intl.DateTimeFormat('en-US',{timeZone:'America/Los_Angeles',timeZoneName:'longOffset'});
const decimal = new Intl.NumberFormat('en-US',{maximumFractionDigits:1});
const rad = Math.PI / 180;

function requestUrl(base, params) {
  const url = new URL(base);
  for (const [name,value] of Object.entries(params)) url.searchParams.set(name,value);
  return url;
}
function trustedLink(value) {
  try { const url = new URL(value); return url.protocol === 'https:' ? url.href : undefined; }
  catch { return undefined; }
}
function safeImage(value, host) {
  const url = trustedLink(value);
  return url && (!host || new URL(url).hostname === host) ? url : undefined;
}
function publishedDate(day, extra = 0) {
  return new Date(Date.parse(day + 'T12:00:00Z') + extra*86400000).toISOString().slice(0,10);
}
function pacificOffset(day) {
  return offsetFormat.formatToParts(new Date(day+'T12:00:00Z')).find(x=>x.type==='timeZoneName').value.replace('GMT','');
}
function isoUtc(value) {
  return typeof value === 'string' ? value.replace(' ','T') + 'Z' : undefined;
}
function distanceNm(lat,lon) {
  const h = Math.sin((lat-sf.lat)*rad/2)**2 + Math.cos(lat*rad)*Math.cos(sf.lat*rad)*Math.sin((lon-sf.lon)*rad/2)**2;
  return 3440.065*2*Math.asin(Math.sqrt(Math.min(1,h)));
}
async function upstream(url, sec, init) {
  const response = await fetch(url, {
    ...init,
    signal: AbortSignal.timeout(9500),
    cf:{cacheEverything:sec>0,cacheTtlByStatus:{'200-299':sec,'400-599':0}}
  });
  if (!response.ok) throw new Error('HTTP '+response.status);
  return response;
}
async function json(url, sec, init) { return (await upstream(url,sec,init)).json(); }
async function text(url, sec, init) { return (await upstream(url,sec,init)).text(); }
function needed(value) {
  if (!value) throw new Error('No data');
  return value;
}
function clockTime(timestamp) {
  return new Intl.DateTimeFormat('en-US',{timeZone:'America/Los_Angeles',hour:'numeric',minute:'2-digit'}).format(new Date(timestamp));
}

async function seismic() {
  const end = Math.floor(Date.now()/60000)*60000 - 4*60000;
  const url = requestUrl('https://service.earthscope.org/fdsnws/dataselect/1/query',{
    net:'IU',sta:'ANMO',loc:'00',cha:'BHZ',
    starttime:new Date(end - 180000).toISOString(),endtime:new Date(end).toISOString(),
    format:'geocsv.inline',nodata:'404',
  });
  const data = await text(url,55);
  const samples = [];
  let timestamp;
  for (const line of data.split('\n')) {
    const match = line.match(/^(\d{4}-\d{2}-\d{2}T[^,]+Z),\s*(-?\d+)/);
    if (!match) continue;
    samples.push(Number(match[2]));
    timestamp = match[1];
  }
  if (samples.length < 20) throw new Error('Insufficient recorded samples');
  const step = Math.ceil(samples.length / 215);
  const trace = [];
  for (let i = 0; i < samples.length; i += step) {
    const slice = samples.slice(i,i+step);
    trace.push([Math.min(...slice),Math.max(...slice)]);
  }
  return {title:'3-minute trace',sub:'ANMO · Albuquerque area',time:timestamp,trace,label:'Recorded'};
}

async function tide(day) {
  const common = {station:'9414290',datum:'MLLW',time_zone:'gmt',units:'english',format:'json'};
  const utcDay = new Date().toISOString().slice(0,10);
  const [levels,prediction] = await Promise.allSettled([
    json(requestUrl(tideBase,{...common,product:'water_level',begin_date:publishedDate(utcDay,-1).replaceAll('-',''),end_date:utcDay.replaceAll('-','')}),120),
    json(requestUrl(tideBase,{...common,product:'predictions',interval:'hilo',begin_date:day.replaceAll('-',''),end_date:publishedDate(day,2).replaceAll('-','')}),900),
  ]);
  let data = levels.status === 'fulfilled' ? levels.value.data : null;
  if (!data?.length) data = (await json(requestUrl(tideBase,{...common,product:'water_level',date:'latest'}),120)).data;
  const last = needed(data?.at(-1));
  const picks = prediction.status === 'fulfilled' ? prediction.value.predictions : [];
  const next = picks?.find(x=>Date.parse(isoUtc(x.t))>Date.now());
  const trace = data.slice(-105).map(x=>Number(x.v)).filter(Number.isFinite);
  return {title:decimal.format(Number(last.v))+' ft',sub:next ? (next.type==='H'?'High':'Low')+' at '+clockTime(isoUtc(next.t))+' · MLLW' : 'Measured relative to MLLW',trace,time:isoUtc(last.t),label:'Measured'};
}
async function battery(day) {
  const csv = await text('https://www.caiso.com/outlook/current/storage.csv',270);
  const rows = csv.split('\n').map(line=>line.trim().split(',')).filter(([time,value])=>/^\d\d:\d\d$/.test(time)&&value?.trim()&&Number.isFinite(Number(value)));
  const last = needed(rows.at(-1));
  const mw = Number(last[1]);
  const time = day+'T'+last[0]+':00'+pacificOffset(day);
  return {title:decimal.format(Math.abs(mw))+' MW',sub:mw < 0 ? 'Charging' : mw > 0 ? 'Discharging' : 'Idle',time,trace:rows.slice(-65).map(x=>Number(x[1])),label:'5-min data'};
}
async function planes() {
  const data = await json('https://api.adsb.lol/v2/lat/37.7749/lon/-122.4194/dist/30',165);
  const aircraft = (data.ac ?? []).filter(p=>Number.isFinite(p.lat)&&Number.isFinite(p.lon)&&p.alt_baro!=='ground'&&p.seen_pos<45)
    .map(p=>({...p,distance:distanceNm(p.lat,p.lon)})).sort((a,b)=>a.distance-b.distance);
  const flight = aircraft[0];
  if (!flight) return {title:'No aircraft in range',sub:'Latest receiver sample',time:data.now};
  const callsign = flight.flight?.trim().toUpperCase();
  const alt = Number.isFinite(flight.alt_baro) ? decimal.format(flight.alt_baro)+' ft' : '';
  let routeText = '';
  if (/^[A-Z0-9]{3,8}$/.test(callsign||'')) {
    try {
      const route = (await json('https://api.adsbdb.com/v0/callsign/'+callsign,600)).response?.flightroute;
      for (const port of [route?.origin,route?.destination]) {
        if (port && Number.isFinite(port.latitude) && distanceNm(port.latitude,port.longitude)<100) {
          routeText = route.destination?.iata_code ? 'To '+route.destination.iata_code+' · callsign match' : '';
          break;
        }
      }
    } catch {}
  }
  return {title:callsign||flight.r||'Nearby aircraft',sub:[flight.distance.toFixed(1)+' NM',alt,routeText].filter(Boolean).join(' · '),time: data.now < 1e12 ? data.now*1000 : data.now};
}
async function quake() {
  const end = new Date().toISOString();
  const start = new Date(Date.now()-7*86400000).toISOString();
  const url = requestUrl('https://earthquake.usgs.gov/fdsnws/event/1/query',{format:'geojson',latitude:sf.lat,longitude:sf.lon,maxradiuskm:180,minmagnitude:1.5,limit:1,orderby:'time',starttime:start.slice(0,10),endtime:end.slice(0,10)});
  url.searchParams.delete('endtime');
  const data = await json(url,120);
  const event = data.features?.[0]?.properties;
  return event ? {title:'M '+Number(event.mag).toFixed(1),sub:event.place,time:event.time,url:trustedLink(event.url)} : {title:'No quakes in range',sub:'M1.5+ within 180 km in this search'};
}
async function birds() {
  const query = '{detections(first: 12, ne: {lat: 37.99, lon: -122.12}, sw: {lat: 37.62, lon: -122.56}, classifications: ["avian"], confidenceGte: 0.82) {nodes {timestamp confidence species {commonName imageUrl}}}}';
  const data = await json('https://app.birdweather.com/graphql',0,{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({query})});
  if (data.errors) throw new Error('BirdWeather query failed');
  const bird = data.data?.detections?.nodes?.[0];
  return bird ? {title:bird.species?.commonName,sub:'Audio identification · '+Math.round(bird.confidence*100)+'% confidence',image:safeImage(bird.species?.imageUrl,'media.birdweather.com'),time:bird.timestamp,label:'Detected'} :
    {title:'No recent bird matches',sub:'Nearby stations · 82% confidence cutoff',label:'Checked'};
}
async function departures() {
  const url = 'https://api.bart.gov/api/etd.aspx?cmd=etd&orig=EMBR&key=MW9S-E7SL-26DU-VV8V&json=y';
  const root = (await json(url,50)).root;
  const rows = (root.station?.[0]?.etd ?? []).flatMap(d=>d.estimate.map(e=>({destination:d.destination,color:e.color,mins:e.minutes==='Leaving'?0:Number(e.minutes)})))
    .filter(d=>Number.isFinite(d.mins)).sort((a,b)=>a.mins-b.mins);
  if (!rows.length) return {title:'No departures listed',sub:'BART · Embarcadero'};
  const first = rows[0];
  const next = rows[1];
  return {title:first.mins ? first.mins+' min' : 'Leaving',sub:first.destination+(next?' · then '+next.destination+' '+next.mins+' min':''),label:'Predicted',stamp:root.time?.replace(/:\d{2} /,' ')};
}
async function bikes() {
  const data = await json('https://api.citybik.es/v2/networks/bay-wheels',100);
  const stations = data.network?.stations ?? [];
  const publicDock = stations.filter(s=>s.latitude && s.longitude && s.empty_slots!==null)
    .sort((a,b)=>distanceNm(a.latitude,a.longitude)-distanceNm(b.latitude,b.longitude))[0];
  const s = needed(publicDock);
  return {title:s.free_bikes+' bikes',sub:s.empty_slots+' open docks · '+s.name,time:s.timestamp};
}
async function iss() {
  const s = await json('https://api.wheretheiss.at/v1/satellites/25544',25);
  const hemisphere = (value, pos, neg) => Math.abs(value).toFixed(1)+'° '+(value>=0?pos:neg);
  return {title:decimal.format(s.altitude)+' km',sub:hemisphere(s.latitude,'N','S')+' · '+hemisphere(s.longitude,'E','W'),time:s.timestamp*1000,label:'Position'};
}
async function river() {
  const url = 'https://api.waterdata.usgs.gov/ogcapi/v0/collections/latest-continuous/items?monitoring_location_id=USGS-11447650&parameter_code=00060&f=json';
  const s = needed((await json(url,270)).features?.[0]?.properties);
  return {title:decimal.format(Number(s.value))+' ft³/s',sub:'Freeport, CA · river flow',time:s.time,label:'Measured'};
}
async function sightings() {
  const url = requestUrl('https://api.inaturalist.org/v1/observations',{lat:sf.lat,lng:sf.lon,radius:20,quality_grade:'research',photos:true,order_by:'created_at',per_page:4});
  const s = (await json(url,550,{headers:{'User-Agent':agent}})).results?.[0];
  if (!s) return {title:'No recent reports',sub:'Research-grade observations within 20 km'};
  const picture = s.photos?.[0]?.url?.replace('/square.','/medium.');
  return {title:s.taxon?.preferred_common_name||s.taxon?.name||'Wildlife sighting',sub:s.place_guess,time:s.created_at,image:safeImage(picture),url:'https://www.inaturalist.org/observations/'+s.id,label:'Reported'};
}
async function sfo() {
  const xml = await text('https://nasstatus.faa.gov/api/airport-status-information',90);
  if (!xml.includes('<AIRPORT_STATUS_INFORMATION')) throw new Error('Unexpected FAA feed');
  const listed = /<(?:ARPT|Airport)>\s*SFO\s*<\//i.test(xml);
  const stamp = xml.match(/<Update_Time>([^<]+)<\/Update_Time>/)?.[1];
  return {title:listed?'SFO advisory listed':'No SFO advisory',sub:listed?'See the current FAA traffic status':'Latest FAA advisory feed',time:stamp,url:listed?'https://nasstatus.faa.gov/':null};
}
async function roads() {
  const data = await json('https://cwwp2.dot.ca.gov/data/d4/cctv/cctvStatusD04.json',100);
  const cameras = (data.data ?? []).map(x=>x.cctv).filter(x=>x?.inService==='true'&&x.location?.nearbyPlace==='San Francisco');
  const cam = needed(cameras.find(x=>/6th Street/i.test(x.location.locationName)) ?? cameras[0]);
  const image = needed(safeImage(cam.imageData?.static?.currentImageURL,'cwwp2.dot.ca.gov'));
  return {image:image+(image.includes('?')?'&':'?')+'v='+Math.floor(Date.now()/120000),alt:'Caltrans traffic camera in San Francisco',sub:cam.location.locationName.replace(/^TV\d+\s*--\s*/,''),label:'Snapshot'};
}
async function radio() {
  const s = needed((await json('https://somafm.com/songs/groovesalad.json',50)).songs?.[0]);
  return {title:s.title,sub:s.artist,time:Number(s.date)*1000,label:'Track'};
}
async function earth() {
  const records = await json('https://epic.gsfc.nasa.gov/api/natural',1800);
  const item = needed(records[0]);
  const date = item.date.slice(0,10);
  if (!/^\d{4}-\d{2}-\d{2}$/.test(date) || !/^epic_[a-z0-9_]+$/i.test(item.image)) throw new Error('Unexpected EPIC metadata');
  const image = 'https://epic.gsfc.nasa.gov/archive/natural/'+date.replaceAll('-','/')+'/jpg/'+item.image+'.jpg';
  return {image,alt:'NASA DSCOVR photograph of the whole Earth',sub:'NASA EPIC · '+date,time:isoUtc(item.date),label:'Latest photo'};
}
async function daylight(day) {
  const url = requestUrl('https://api.sunrise-sunset.org/json',{date:day,lat:sf.lat,lng:sf.lon,formatted:'0'});
  const data = needed((await json(url,900)).results);
  const cycle = 29.530588853;
  const days = (Date.parse(day+'T20:00:00Z') - Date.parse('2000-01-06T18:14:00Z')) / 86400000;
  const phase = ((days % cycle) + cycle) % cycle;
  const names = ['New moon','Waxing crescent','First quarter','Waxing gibbous','Full moon','Waning gibbous','Last quarter','Waning crescent'];
  return {title:names[Math.round(phase/cycle*8)%8],sub:'Sunrise '+clockTime(data.sunrise)+' · sunset '+clockTime(data.sunset),stamp:'Approx. moon phase',label:'Today'};
}
async function launch() {
  const data = await json('https://ll.thespacedevs.com/2.3.0/launches/upcoming/?limit=1&mode=list',1700);
  const next = needed(data.results?.[0]);
  return {title:next.name,sub:[next.status?.abbrev,next.net?new Date(next.net).toLocaleString('en-US',{timeZone:'America/Los_Angeles',month:'short',day:'numeric',hour:'numeric',minute:'2-digit'}):null].filter(Boolean).join(' · '),time:next.net,label:'Scheduled'};
}
async function map() {
  const url = 'https://api.openstreetmap.org/api/0.6/changesets.json?bbox=-122.55,37.67,-122.34,37.86&closed=true';
  const first = (await json(url,275,{headers:{'User-Agent':agent}})).changesets?.[0];
  return first ? {title:first.tags?.comment||'Map update',sub:first.changes_count+' changes · SF area',url:'https://www.openstreetmap.org/changeset/'+first.id,time:first.closed_at,label:'Recent'} :
    {title:'No matching edit',sub:'San Francisco map area'};
}
async function history(day) {
  const url = 'https://en.wikipedia.org/api/rest_v1/feed/onthisday/selected/'+day.slice(5).replace('-','/');
  const items = (await json(url,1800,{headers:{'Api-User-Agent':agent}})).selected ?? [];
  const entry = needed(items[Math.floor(Date.now()/1800000)%items.length]);
  const page = entry.pages?.[0];
  return {title:String(entry.year),sub:entry.text?.slice(0,170),image:safeImage(page?.thumbnail?.source,'upload.wikimedia.org'),url:trustedLink(page?.content_urls?.desktop?.page),label:'Today'};
}
async function news() {
  const url = requestUrl('https://api.gdeltproject.org/api/v2/doc/doc',{query:'"Bay Bridge"',mode:'artlist',format:'json',maxrecords:5,timespan:'24h',sort:'datedesc'});
  const list = (await json(url,850)).articles;
  const latest = list?.[0];
  return latest ? {title:latest.title?.slice(0,106),sub:latest.domain,url:trustedLink(latest.url),label:'Coverage'} :
    {title:'No recent matches',sub:'GDELT · monitored coverage in the last day'};
}
async function album(day) {
  const response = await albumsResponse(new URLSearchParams({date:day.slice(5),before:day.slice(0,4)}));
  if (!response.ok) throw new Error('Album catalog unavailable');
  const items = (await response.json()).albums;
  return items?.length ? {items:items.slice(0,15)} : {title:'No dated albums found',sub:'Wikidata · '+day.slice(5),label:'Daily'};
}
async function dsn() {
  const xml = await text('https://eyes.nasa.gov/dsn/data/dsn.xml',35);
  if (!xml.startsWith('<dsn>') || !xml.includes('<station')) throw new Error('Unexpected DSN status');
  const active = new Set();
  for (const match of xml.matchAll(/<(?:upSignal|downSignal)\s+([^>]+)>/g)) {
    const attributes = match[1];
    if (/\bactive="true"/.test(attributes)) {
      const craft = attributes.match(/\bspacecraft="([^"]+)"/)?.[1];
      if (craft) active.add(craft);
    }
  }
  const timestamp = Number(xml.match(/timeUTC="(\d+)"/)?.[1]);
  const names = [...active];
  return {
    title: names.length ? names.length+' spacecraft' : 'No active signals',
    sub: names.length ? names.slice(0,6).join(' · ') : 'NASA Deep Space Network',
    time: Number.isFinite(timestamp) ? timestamp : null, label:'Signals',
  };
}

const routes = {seismic,tide,battery,planes,quake,birds,departures,bikes,iss,river,sightings,sfo,roads,radio,earth,daylight,launch,map,history,news,album,dsn};
const cadences = {seismic:50,tide:90,battery:240,planes:160,quake:100,birds:120,departures:45,bikes:90,iss:20,river:240,sightings:500,sfo:90,roads:90,radio:45,earth:1500,daylight:850,launch:1500,map:250,history:1500,news:800,album:1500,dsn:35};
export default {
  async fetch(request, html) {
    const url = new URL(request.url);
    if (request.method !== 'GET') return new Response(null,{status:405,headers:{Allow:'GET'}});
    if (url.pathname === '/') return new Response(html,{headers:{'Content-Type':'text/html; charset=utf-8'}});
    const id = url.pathname.match(/^\/api\/feed\/([a-z]+)$/)?.[1];
    if (!id || !Object.hasOwn(routes,id)) return new Response('Not found',{status:404});
    const day = pacific.format(new Date());
    try {
      const data = await routes[id](day);
      return Response.json(data,{headers:{'Cache-Control':'public, max-age='+cadences[id]}});
    } catch (error) {
      console.warn(id,error?.message||'Feed error');
      return Response.json({error:'Feed unavailable'},{status:503,headers:{'Cache-Control':'no-store'}});
    }
  },
};
