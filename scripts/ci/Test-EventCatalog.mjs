import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";

const root = fileURLToPath(new URL("../../", import.meta.url));
const read = (file) => fs.readFileSync(path.join(root, file), "utf8");
const codes = new Set();
for (const dir of ["service-runtime/host/src", "service-runtime/setup/src", "control-center/src-tauri/src"]) {
  for (const file of fs.readdirSync(path.join(root, dir), { recursive: true })) {
    if (!file.endsWith(".rs")) continue;
    const source = read(path.join(dir, file)).replace(/#\[cfg\(test\)\]\s*mod tests\s*\{[\s\S]*?^\}/gm, "");
    // The setup and preview wrappers supply the area; their callers pass severity then code.
    for (const [, code] of source.matchAll(/\bEvent(?:Area|Severity)::\w+,\s*"([^"]+)"/g)) {
      codes.add(code);
    }
  }
}

const rows = new Set([...read("docs/event-log-policy.md").matchAll(/^\|\s*`([^`]+)`\s*\|/gm)].map((match) => match[1]));
const catalogs = fs.readdirSync(path.join(root, "control-center/src/i18n"))
  .filter((name) => name.endsWith(".json"))
  .map((name) => [name, JSON.parse(read(`control-center/src/i18n/${name}`))]);
if (!codes.size || catalogs.length !== 10) throw new Error("Expected Rust Event codes and ten catalogs");
const issues = [];
for (const code of codes) {
  if (!rows.has(code)) issues.push(`Missing policy row: ${code}`);
  const missing = catalogs.filter(([, catalog]) => !catalog[`event.${code}`]?.trim());
  if (missing.length) issues.push(`Missing event.${code}: ${missing.map(([name]) => name).join(", ")}`);
}
if (issues.length) throw new Error(issues.join("\n"));
console.log(`Verified ${codes.size} emitted Event codes against policy and ${catalogs.length} catalogs.`);
