# Run copcity.net on your own server

One small program serves both the website and the drone data, and keeps the
data in a single SQLite file. Cloudflare and GitHub Pages aren't needed.

Only aircraft positions are accepted, stored and served. Operator (pilot)
location never reaches the server.

You need a Linux server you can log in to as an administrator, with
[Docker and its Compose plugin](https://docs.docker.com/engine/install/). On
Ubuntu 24.04: `sudo apt install docker.io docker-compose-v2 docker-buildx git`.

## 1. DNS

Point these names at the server's public IP:

| Type | Name | Value | Needed for |
|---|---|---|---|
| A | `@` | server IP | the website |
| CNAME | `www` | `copcity.net` | the `www` address |
| A | `api` | server IP | stations, which upload to `api.copcity.net` |

The website itself only needs the first one.

## 2. Check what is already using the web ports

```
sudo ss -tlnp | grep -E ':(80|443|8787) '
```

- Nothing on 80 or 443: use **3a**.
- Something there (nginx, Apache, Caddy, a control panel): use **3b**, which
  leaves it running.
- Something on 8787: choose another `APP_PORT` in step 3.

## 3. Get the files

```
git clone https://github.com/clownpenisdotfart/drone-log.git
cd drone-log/server
cp .env.example .env
chmod 600 .env
```

In `.env`, make `SITES` list only names whose DNS already points at the server.

### 3a. Nothing else is using ports 80 and 443

Ports 80 and 443 must be open in the server's firewall and in the hosting
provider's firewall, if it has one. Then:

```
sudo docker compose --profile web up -d --build
```

This also starts Caddy, which gets the HTTPS certificate and renews it.

### 3b. A web server is already running

Start only the app. It listens on `127.0.0.1:8787`, so it isn't reachable from
outside:

```
sudo docker compose up -d --build
```

Then add a site to the existing web server. Leave out `api.copcity.net` below
until its DNS record exists. For nginx, in `/etc/nginx/conf.d/copcity.conf`:

```
server {
    listen 80;
    server_name copcity.net www.copcity.net api.copcity.net;
    location / {
        proxy_pass http://127.0.0.1:8787;
    }
}
```

Check and reload it with `sudo nginx -t && sudo systemctl reload nginx`, then
add HTTPS with [Certbot](https://certbot.eff.org/):
`sudo certbot --nginx -d copcity.net -d www.copcity.net -d api.copcity.net`.

For another web server or a control panel, set up a reverse proxy from those
names to `http://127.0.0.1:8787` and turn on its HTTPS option.

## 4. Check it

```
curl http://127.0.0.1:8787/api/live     # on the server
curl https://copcity.net/api/live       # from anywhere
```

Both should print a line starting with `{"generated":`. Then open
https://copcity.net. The map stays empty until a station uploads something.

If the second one fails, look at `sudo docker compose logs caddy`. The usual
causes are DNS that hasn't updated yet or a closed port 80 or 443.

## 5. Add a station

In `server/`, `sudo python3 add_stations.py 5` creates codes for station-1 to
station-5, restarts the app and prints them. Give one to each board with
`tools/station_setup` (see the main README). Running it again prints the same
codes.

To choose your own names, make a token with `openssl rand -hex 24` and put it in `.env`:

```
NODE_TOKENS='{"THE_TOKEN":"eastside"}'
```

Run the same `up` command from step 3 again to apply it. A station's name can be read by
anyone through the API, so name stations by area, not by who hosts them.

## Map background

The maps use OpenStreetMap unless `CARTO_KEY` is set in `.env`, which switches
them to CARTO's plainer dark map. Keys are free for non-commercial use at
https://carto.com/basemaps/apikey. Visitors' browsers can see the key, so
restrict it to your domain names in the CARTO dashboard. Run the `up` command
again after changing it.

## Visitor stats

Set `MATOMO_URL` and `MATOMO_SITE_ID` in `.env` to count visits in a Matomo you
already run, then run the `up` command again. The site sets no cookies, and log
files opened on the log page still never leave the browser.

## Later

- **Update:** `git pull`, then the same `up` command from step 3.
- **Back up:** with the app stopped (`sudo docker compose stop app`), run
  `sudo docker compose cp app:/data ./backup`, then start it again with
  `sudo docker compose start app`.
- **Stop:** `sudo docker compose --profile web down`. Adding `-v` also deletes
  the data.
- **Without Docker:** with Node.js 22.13 or newer, run `npm start` in `server/`
  with `NODE_TOKENS` and `DB_FILE` set in the environment.
