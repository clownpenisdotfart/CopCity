# Website + drone data API for your own server. Build from the repository root.
FROM node:24-slim
WORKDIR /app
COPY docs ./docs
COPY server/package.json server/schema.sql ./server/
COPY server/src ./server/src
COPY server/standalone ./server/standalone
RUN mkdir /data && chown node:node /data
USER node
ENV HOST=0.0.0.0 PORT=8787 DB_FILE=/data/drone-log.db
VOLUME /data
CMD ["node", "server/standalone/server.mjs"]
