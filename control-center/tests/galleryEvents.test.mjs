import assert from "node:assert/strict";
import { after, test } from "node:test";
import cases from "../../shared/gallery-rule-cases.json" with { type: "json" };

globalThis.window = { location: { search: "?events-archive" } };
after(() => { delete globalThis.window; });
const { browserGalleryAdapter: gallery } = await import("../src/app/runtimeAdapters/browserGalleryAdapter.ts");
const { galleryEventReader } = await import("../src/app/runtimeAdapters/browserGalleryAdapter.ts");

test("shared event rules select, limit and count the same records as Rust", async () => {
  const events = cases.events.map(([ts, severity, area]) => ({ ts, severity, area }));
  const reader = galleryEventReader(() => events);
  const times = rows => rows.map(row => row.ts);
  assert.deepEqual(times(await reader.loadRecentActivity()), cases.recent);
  for (const { filter, limit, expected } of cases.lists) {
    assert.deepEqual(times(await reader.listEvents(filter, limit)), expected);
  }
  for (const { now, ...expected } of cases.summaries) {
    const { sources, ...counts } = await galleryEventReader(() => events, () => now).loadEventLogSummary();
    assert.deepEqual(counts, expected);
  }
});

test("recent activity keeps only eligible info and notice events, oldest first", async () => {
  const recent = await gallery.loadRecentActivity();
  assert.deepEqual(recent.map((event) => event.code), [
    "service-installed", "service-started", "service-health-changed", "service-health-changed",
    "preview-helper-connected", "profile-verified", "service-started", "profile-applied",
  ]);
});

test("summary includes the seven-day boundary but excludes older warnings and errors", async () => {
  const { total, warnings, errors } = await gallery.loadEventLogSummary();
  assert.deepEqual({ total, warnings, errors }, { total: 21, warnings: 4, errors: 3 });
});
