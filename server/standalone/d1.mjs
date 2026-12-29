// The small part of Cloudflare's D1 API that src/index.js uses, on top of a
// local SQLite file, so the same code runs on Cloudflare or on your own server.
import { DatabaseSync } from 'node:sqlite';

class Statement {
  constructor(stmt, args = []) {
    this.stmt = stmt;
    this.args = args;
  }
  bind(...args) {
    return new Statement(this.stmt, args);
  }
  exec() {
    // SELECTs report columns; writes do not.
    if (this.stmt.columns().length) return { success: true, results: this.stmt.all(...this.args), meta: { changes: 0 } };
    const r = this.stmt.run(...this.args);
    return { success: true, results: [], meta: { changes: Number(r.changes), last_row_id: Number(r.lastInsertRowid) } };
  }
  async all() { return this.exec(); }
  async run() { return this.exec(); }
  async first(column) {
    const row = this.exec().results[0] ?? null;
    return row && column ? row[column] : row;
  }
}

export function openD1(file, schema) {
  const db = new DatabaseSync(file);
  db.exec('PRAGMA journal_mode = WAL; PRAGMA synchronous = NORMAL; PRAGMA busy_timeout = 5000;');
  db.exec(schema);
  return {
    prepare: sql => new Statement(db.prepare(sql)),
    // Like D1, a batch is one transaction: all of it is stored, or none.
    async batch(statements) {
      db.exec('BEGIN IMMEDIATE');
      try {
        const out = statements.map(s => s.exec());
        db.exec('COMMIT');
        return out;
      } catch (e) {
        db.exec('ROLLBACK');
        throw e;
      }
    },
    close: () => db.close(),
  };
}
