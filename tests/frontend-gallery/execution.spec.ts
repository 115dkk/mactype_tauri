import { expect, test } from "@playwright/test";
import fs from "node:fs";
import path from "node:path";
import { galleryLocales, gallerySkins } from "./windows";
import {
  type ServiceCapabilityInput,
  type ServiceCapabilityProjection,
} from "../../control-center/src/app/runtimeAdapters/serviceCapabilityPolicy";
import {
  galleryExecutionStatus,
  transitionGalleryRunProfile,
} from "../../control-center/src/app/runtimeAdapters/browserGalleryExecution";
import { type ExecutionStatus } from "../../control-center/src/app/model";
import { galleryRoot, defaultWindow, overflowingElements, openServiceDetails, openSharedServiceRow, openLegacyControls } from "./fixtures";
import { installRuntimeFaults, runtimeFaultSnapshot } from "./runtimeFaults";

const serviceCapabilityCases = JSON.parse(
  fs.readFileSync(path.join(__dirname, "..", "..", "shared", "service-capability-cases.json"), "utf8"),
) as Array<{ name: string; input: ServiceCapabilityInput; expected: ServiceCapabilityProjection }>;

function galleryCapabilities(status: ExecutionStatus): ServiceCapabilityProjection {
  const { canInstall, canRemove, canStart, canStop, canRepair, canUpgrade } = status.systemService;
  return {
    canInstall, canRemove, canStart, canStop, canRepair, canUpgrade,
    systemModesSupported: status.systemModesSupported,
    migrationAvailable: status.legacyMacTray?.migrationAvailable ?? false,
  };
}

for (const fixture of [
  { name: "legacy-tray-conflict-present", query: "system-service=ready&service-runtime=stopped&legacy-tray=trusted-current" },
  { name: "foreign-backend", query: "system-service=foreign-service&service-runtime=running" },
  { name: "inaccessible-installation", query: "system-service=inaccessible-service&service-runtime=unknown" },
  { name: "stopped-current-package-not-installed", query: "system-service=ready&service-runtime=stopped&service-package=not-installed" },
  { name: "stopped-current-package-incomplete", query: "system-service=ready&service-runtime=stopped&service-package=incomplete" },
  { name: "stopped-current-package-untrusted", query: "system-service=ready&service-runtime=stopped&service-package=untrusted" },
]) {
  test(`gallery preserves Rust capability gates for ${fixture.name}`, async ({ page }) => {
    const query = `${fixture.query}&legacy=migration-available&legacy-state=stopped`;
    const capabilityCase = serviceCapabilityCases.find((candidate) => candidate.name === fixture.name);
    if (!capabilityCase) throw new Error(`Missing shared capability case: ${fixture.name}`);
    const status = galleryExecutionStatus(new URLSearchParams(query));
    expect(galleryCapabilities(status), fixture.name).toEqual(capabilityCase.expected);
    const designated = transitionGalleryRunProfile(status, "Profiles\\Gallery.ini", false);
    expect(galleryCapabilities(designated), `${fixture.name} after designation`).toEqual(capabilityCase.expected);

    await page.goto(`/?view=execution&gallery=1&lang=en&${query}`, { waitUntil: "networkidle" });
    await openServiceDetails(page);
    const migrate = page.locator('[data-service-backend="legacy-mactray"]').getByRole("button", { name: "Migrate", exact: true });
    if (fixture.name === "legacy-tray-conflict-present") await expect(migrate).toBeDisabled();
    else await expect(migrate).toBeEnabled();
    expect(await overflowingElements(page)).toEqual([]);
  });
}

const executionStateGallery = [
  { id: "ready", query: "system-service=ready", expected: "Running" },
  { id: "degraded", query: "system-service=degraded", expected: "Running" },
  { id: "initializing", query: "system-service=initializing", expected: "Running" },
  { id: "health-unknown", query: "system-service=unknown-health", expected: "Running" },
  { id: "stopped", query: "system-service=ready&service-runtime=stopped", expected: "Stopped" },
  { id: "stopped-no-profile", query: "system-service=ready&service-runtime=stopped&profile-unapplied=1", expected: "No run profile" },
  { id: "starting", query: "system-service=ready&service-runtime=start-pending", expected: "Starting" },
  { id: "stopping", query: "system-service=ready&service-runtime=stop-pending", expected: "Stopping" },
  { id: "paused", query: "system-service=ready&service-runtime=paused", expected: "Paused" },
  { id: "runtime-unknown", query: "system-service=ready&service-runtime=unknown", expected: "Unknown state" },
  { id: "failed", query: "system-service=failed", expected: "Service configuration needs repair." },
  { id: "outdated", query: "system-service=outdated", expected: "Update required" },
  { id: "profile-mismatch", query: "system-service=profile-mismatch", expected: "Service running with a different profile" },
  { id: "not-installed", query: "system-service=migration-available", expected: "Install service" },
  { id: "foreign-service", query: "system-service=foreign-service", expected: "different configuration" },
  { id: "inaccessible-service", query: "system-service=inaccessible-service", expected: "Inaccessible" },
  { id: "removal-pending", query: "system-service=delete-pending", expected: "Removal pending" },
  { id: "appinit-running", query: "system-service=legacy-conflict&legacy=migration-available&raw-active=1", expected: "Service running while AppInit conflicts" },
  { id: "appinit-stopped", query: "system-service=legacy-conflict&service-runtime=stopped", expected: "AppInit registry mode is active" },
  { id: "legacy-migration-running", query: "system-service=migration-available&legacy=migration-available&legacy-state=running", expected: "Legacy MacTray was detected." },
  { id: "legacy-migration-stopped", query: "system-service=migration-available&legacy=migration-available&legacy-state=stopped", expected: "Legacy MacTray was detected." },
  { id: "legacy-transition", query: "system-service=migration-available&legacy=migration-available&legacy-state=start-pending", expected: "A legacy MacTray service must be resolved first" },
  { id: "legacy-restart-pending", query: "system-service=ready&service-runtime=stopped&legacy=migration-available&legacy-restart-pending=1", expected: "Restart Windows to finish switching" },
  { id: "legacy-foreign", query: "system-service=migration-available&legacy=foreign", expected: "A foreign legacy MacTray service was detected" },
  { id: "legacy-uncertain", query: "system-service=migration-available&legacy=inaccessible", expected: "Legacy MacTray service status could not be verified" },
  { id: "mactray-current-session", query: "system-service=migration-available&legacy-tray=trusted-current", expected: "Existing MacTray is running" },
  { id: "mactray-other-session", query: "system-service=migration-available&legacy-tray=trusted-other", expected: "MacTray is running in another user session" },
  { id: "mactray-untrusted-process", query: "system-service=migration-available&legacy-tray=untrusted", expected: "Check this copy of MacTray" },
  { id: "mactray-process-unknown", query: "system-service=migration-available&legacy-tray=unknown", expected: "MacTray tray mode status is unavailable" },
  { id: "mactray-autostart", query: "system-service=migration-available&legacy-startup=hkcu-run", expected: "MacTray autostart must be disabled" },
  { id: "mactray-autostart-untrusted", query: "system-service=migration-available&legacy-startup=untrusted", expected: "A MacTray autostart entry could not be trusted" },
  { id: "mactray-autostart-unknown", query: "system-service=migration-available&legacy-startup=unknown", expected: "MacTray autostart status is unavailable" },
  { id: "native-running-with-mactray", query: "system-service=ready&legacy-tray=trusted-current", expected: "Existing MacTray is running" },
] as const;

for (const state of executionStateGallery) {
  test(`execution state gallery captures ${state.id}`, async ({ page }, testInfo) => {
    await page.goto(`/?view=execution&gallery=1&lang=en&${state.query}`, { waitUntil: "networkidle" });

    const summary = page.locator("[data-service-summary]");
    await expect(summary).toContainText(state.expected);
    await expect(page.locator("details.service-row[open]")).toHaveCount(0);
    expect(await overflowingElements(page)).toEqual([]);
    await page.screenshot({
      path: path.join(galleryRoot, `${testInfo.project.name}-execution-state-${state.id}-en.png`),
      fullPage: true,
    });
  });
}

for (const publication of [
  { state: "published", query: "" },
  { state: "unknown", query: "&profile-unapplied=1" },
  { state: "unknown", query: "&profile-runtime-missing=1&run-profile-pending=1" },
] as const) {
  test(`run profile notice stays absent when ${publication.state} (${publication.query || "default"})`, async ({ page }) => {
    expect(galleryExecutionStatus(new URLSearchParams(publication.query)).runProfilePublication).toBe(publication.state);
    await page.goto(`/?view=execution&gallery=1&lang=en${publication.query}`, { waitUntil: "networkidle" });
    await expect(page.locator("[data-service-summary]")).toBeVisible();
    await expect(page.locator("[data-run-profile-pending]")).toHaveCount(0);
    await page.getByRole("button", { name: "Refresh status" }).click();
    await expect(page.locator("[data-run-profile-pending]")).toHaveCount(0);
  });
}

for (const service of [
  { runtime: "running", title: "The settings in use are the previous ones", message: "Restarted the service on the settings you saved. Apps without MacType, open now or later, get them; reopen apps that already had MacType to switch them over." },
  { runtime: "stopped", title: "Starting now would run the previous settings", message: "Saved these settings into the run profile. They take effect when you start the service." },
] as const) {
  test(`pending run profile applies calmly while the service is ${service.runtime}`, async ({ page }, testInfo) => {
    await page.goto(`/?view=execution&gallery=1&lang=en&run-profile-pending=1&service-runtime=${service.runtime}&service-delay=1000`, { waitUntil: "networkidle" });
    const notice = page.locator("[data-run-profile-pending]");
    await expect(notice).toHaveAttribute("role", "status");
    await expect(notice.locator("strong")).toHaveText(service.title);
    await expect(notice).toBeInViewport({ ratio: 1 });
    await expect(page.locator(".page-header + [data-run-profile-pending] + [data-service-summary]")).toHaveCount(1);
    // The service page marks exceptional blocks and warning icons explicitly.
    expect(await notice.evaluate((element) => element.matches('[data-prominent-exception], [data-state="attention"], [data-state="critical"], .warning, .warning-text'))).toBe(false);
    await expect(notice.locator('[data-prominent-exception], .warning, .warning-text, .lucide-triangle-alert')).toHaveCount(0);
    await expect(notice.locator(".lucide-file-clock")).toHaveCount(1);
    expect(await overflowingElements(page)).toEqual([]);
    await page.screenshot({
      path: path.join(galleryRoot, `${testInfo.project.name}-execution-state-run-profile-pending-${service.runtime}-en.png`),
      fullPage: true,
    });
    await notice.getByRole("button", { name: "Apply to service", exact: true }).click();
    await expect(notice.getByRole("button")).toBeDisabled();
    await expect(notice.getByRole("button")).toHaveText("Applying");
    await expect(notice).toHaveCount(0);
    await expect(page.locator(".success-message")).toHaveText(service.message);
    await expect(page.locator("[data-service-summary]")).toContainText(service.runtime === "running" ? "Running" : "Stopped");
    await page.getByRole("button", { name: "Refresh status" }).click();
    await expect(notice).toHaveCount(0);
  });
}

test("pending run profile keeps the notice and reports service operation failures", async ({ page }) => {
  await page.goto("/?view=execution&gallery=1&lang=en&run-profile-pending=1&service-fail=republish-profile", { waitUntil: "networkidle" });
  const notice = page.locator("[data-run-profile-pending]");
  await notice.getByRole("button", { name: "Apply to service", exact: true }).click();
  await expect(page.locator(".inline-error")).toBeVisible();
  await expect(page.locator(".inline-error")).not.toContainText("control-center-internal-operation-failed");
  await expect(page.locator(".success-message")).toHaveCount(0);
  await expect(notice.getByRole("button", { name: "Apply to service", exact: true })).toBeEnabled();
});

test("copy review gallery captures the Korean ready service", async ({ page }, testInfo) => {
  await page.goto("/?view=execution&gallery=1&lang=ko&system-service=ready", { waitUntil: "networkidle" });
  const system = page.locator('details.service-row[data-kind="system"]');
  await system.locator("summary").click();
  await expect(system).toContainText("열려 있는 앱과 새로 여는 앱에 프로파일을 적용하고 있습니다.");
  await page.screenshot({
    path: path.join(galleryRoot, `${testInfo.project.name}-copy-review-ready-ko.png`),
    fullPage: true,
  });
});

test("copy review gallery captures the Korean degraded service", async ({ page }, testInfo) => {
  await page.goto("/?view=execution&gallery=1&lang=ko&system-service=degraded", { waitUntil: "networkidle" });
  const system = page.locator('details.service-row[data-kind="system"]');
  await system.locator("summary").click();
  await expect(system).toContainText("서비스는 실행 중");
  await page.screenshot({
    path: path.join(galleryRoot, `${testInfo.project.name}-copy-review-degraded-ko.png`),
    fullPage: true,
  });
});

test("copy review gallery captures the Korean migration explanation", async ({ page }, testInfo) => {
  await page.goto("/?view=execution&gallery=1&lang=ko&system-service=migration-available&legacy=migration-available", { waitUntil: "networkidle" });
  await page.locator("[data-service-summary]").getByRole("button", { name: "마이그레이션" }).click();
  const dialog = page.getByRole("dialog", { name: "레거시 MacTray를 마이그레이션할까요?" });
  await expect(dialog).toBeVisible();
  await expect(dialog).toContainText("Control Center");
  await expect(dialog).toContainText("Windows를 다시 시작할 때까지 레거시 서비스를 그대로 실행하고, 다시 시작한 뒤부터 새 서비스를 사용합니다.");
  await expect(dialog).toContainText("지금 전환하면 열려 있는 프로그램에서 기존 MacType을 바로 제거합니다. 이때 파일 탐색기 같은 프로그램이 예기치 않게 종료될 수 있습니다.");
  await expect(dialog.getByRole("button")).toHaveText(["취소", "지금 전환", "다시 시작할 때 전환"]);
  await page.screenshot({
    path: path.join(galleryRoot, `${testInfo.project.name}-copy-review-migration-ko.png`),
    fullPage: true,
  });
});

test("execution and new system service controls remain interactive", async ({ page }) => {
  const failures: string[] = [];
  page.on("console", (message) => {
    if (message.type() === "error") failures.push(`console: ${message.text()}`);
  });
  page.on("pageerror", (error) => failures.push(`pageerror: ${error.message}`));

  await page.goto("/?view=execution&gallery=1&lang=ko", { waitUntil: "networkidle" });
  await openServiceDetails(page);
  const autostart = page.getByRole("switch", { name: "로그인 시 트레이 시작" });
  await autostart.check();
  await expect(page.getByText("로그인할 때 트레이로 시작합니다.")).toBeVisible();
  await expect(page.getByRole("textbox", { name: "실행 파일의 전체 경로" })).toHaveCount(0);
  await page.getByRole("button", { name: "실행 파일 선택" }).click();
  await expect(page.getByTitle("C:\\Windows\\System32\\notepad.exe", { exact: true })).toBeVisible();
  await page.getByRole("button", { name: "트레이에 등록" }).click();
  await expect(page.locator(".registered-launchers li code").filter({ hasText: "C:\\Windows\\System32\\notepad.exe" })).toBeVisible();
  await page.getByRole("button", { name: "등록 프로그램 실행" }).click();
  await expect(page.getByText(/등록 프로그램 1개를 MacType로 시작/)).toBeVisible();
  await page.getByRole("button", { name: "MacType로 실행" }).click();
  await expect(page.getByText(/MacType을 적용해 앱을 실행했습니다\(PID 4242\)/)).toBeVisible();
  await expect(page.getByRole("heading", { name: "시스템 범위 모드" })).toBeVisible();

  await expect(page.getByText("MacType 시스템 적용 중", { exact: true })).toBeVisible();
  await page.getByRole("button", { name: "새로 여는 앱에 적용 중지" }).click();
  await expect(page.getByText("MacType 시스템 적용 꺼짐", { exact: true })).toBeVisible();
  await expect(page.getByText("MacType 시스템 적용을 잠시 껐습니다.", { exact: true })).toBeVisible();
  await page.locator(".system-injection-action").click();
  await expect(page.getByText("MacType 시스템 적용 중", { exact: true })).toBeVisible();
  await expect(page.getByText("실행 프로필로 서비스를 시작했습니다.", { exact: true })).toBeVisible();

  await expect(page.locator('[data-service-backend="open-source"]')).toContainText("MacType Control Center 서비스");
  await expect(page.locator('[data-service-backend="legacy-mactray"]')).toHaveCount(0);

  const horizontalOverflow = await page.evaluate(() => document.documentElement.scrollWidth > document.documentElement.clientWidth);
  expect(horizontalOverflow, "execution controls must not have horizontal scrolling").toBe(false);
  expect(failures, failures.join("\n")).toEqual([]);
});

test("manual launch only scans on first disclosure and explicit refresh", async ({ page }) => {
  await installRuntimeFaults(page, { view: "execution" });
  await page.goto("/?lang=en", { waitUntil: "networkidle" });
  const scans = async () => (await runtimeFaultSnapshot(page)).calls.filter(call => call.command === "list_manual_launch_candidates").length;
  const toggle = page.locator('[data-kind="manual"] summary');
  await expect(toggle).toBeVisible();
  expect(await scans()).toBe(0);
  await toggle.click();
  await expect.poll(scans).toBe(1);
  await toggle.click();
  await toggle.click();
  await page.locator(".process-picker-tools button").click();
  await expect.poll(scans).toBe(2);
});

test.describe("shared manual launch offers running processes first and file browsing second", () => {
  test.describe.configure({ mode: "parallel" });
  for (const skin of gallerySkins) {
    test(`manual launch offers running processes first and file browsing second ${skin}`, async ({ page }) => {
      await page.goto(`/?view=execution&gallery=1&lang=ko&system-service=ready&skin=${skin}`, { waitUntil: "networkidle" });
      const manualRow = await openSharedServiceRow(page, "manual");

      await expect(manualRow.getByText("실행 중인 앱", { exact: true })).toBeVisible();
      const rows = manualRow.locator(".process-picker-row");
      await expect(rows).toHaveCount(5);
      await expect(rows.nth(0)).toContainText("code.exe");
      await expect(rows.nth(0)).toContainText("Visual Studio Code");
      await expect(rows.nth(0)).toContainText("PID 5678");
      await expect(rows.nth(1)).toContainText("제목 없음 - 메모장");
      await expect(manualRow.getByText("목록에 없는 실행 파일 찾아보기", { exact: true })).toBeVisible();

      const register = manualRow.getByRole("button", { name: "트레이에 등록" });
      await expect(register).toBeDisabled();

      await manualRow.getByLabel("앱 필터").fill("note");
      await expect(rows).toHaveCount(1);
      await expect(rows.first()).toContainText("notepad.exe");

      await manualRow.getByRole("radio", { name: /notepad\.exe/ }).check();
      await expect(manualRow.locator(".target-selection strong")).toHaveText("notepad.exe");
      await expect(manualRow.locator(".target-selection code")).toHaveText("C:\\Tools\\notepad.exe");
      await expect(register).toBeEnabled();

      expect(await overflowingElements(page)).toEqual([]);
    });
  }
});

test("a running legacy service is never claimed as verified system application", async ({ page }) => {
  await page.goto("/?view=execution&gallery=1&lang=ko&system-service=ready&legacy=migration-available", { waitUntil: "networkidle" });
  await openServiceDetails(page);

  const openService = page.locator('[data-service-backend="open-source"]');
  await expect(openService).toBeVisible();
  await expect(openService).toContainText("MacType Control Center 서비스");
  await expect(openService).toContainText("정상");
  await expect(page.getByText("MacType 시스템 적용 중", { exact: true })).toHaveCount(0);
  await expect(openService.locator('[data-state="running-unverified"]')).toBeVisible();

  const legacy = page.locator('[data-service-backend="legacy-mactray"]');
  await expect(legacy).toBeVisible();
  await expect(legacy).toContainText("레거시 MacTray");
  await expect(legacy.getByRole("button", { name: "마이그레이션" })).toBeEnabled();
  await expect(legacy.getByRole("button", { name: "레거시 서비스 제거" })).toBeDisabled();

  await page.getByRole("button", { name: "새로 여는 앱에 적용 중지" }).click();
  await expect(openService.locator('[data-state="legacy-service-migrate"]')).toBeVisible();
  await expect(openService).toContainText("레거시 MacTray 서비스를 먼저 정리해야 합니다");
  await expect(page.locator(".system-injection-action")).toBeDisabled();
  await expect(legacy.getByRole("button", { name: "마이그레이션" })).toBeEnabled();

  expect(await page.evaluate(() => document.documentElement.scrollWidth > document.documentElement.clientWidth)).toBe(false);
});

test("a verified migration cannot be started again while the retired legacy service is stopped", async ({ page }) => {
  await page.goto("/?view=execution&gallery=1&lang=ko&system-service=ready&legacy=migration-available&legacy-state=stopped&legacy-retired=1", { waitUntil: "networkidle" });
  await openServiceDetails(page);

  const openService = page.locator('[data-service-backend="open-source"]');
  await expect(openService.locator('[data-state="active"]')).toBeVisible();
  await expect(openService).toContainText("MacType 시스템 적용 중");

  const legacy = page.locator('[data-service-backend="legacy-mactray"]');
  await expect(legacy).toContainText("중지됨");
  await expect(legacy.getByRole("button", { name: "마이그레이션" })).toBeDisabled();
});

test("a retired stopped legacy service leaves new-service recovery available", async ({ page }) => {
  await page.goto("/?view=execution&gallery=1&lang=ko&system-service=migration-available&legacy=migration-available&legacy-state=stopped&legacy-retired=1", { waitUntil: "networkidle" });
  await openServiceDetails(page);

  const openService = page.locator('[data-service-backend="open-source"]');
  await expect(openService.getByRole("button", { name: "서비스 설치" })).toBeEnabled();
  await expect(openService).not.toContainText("레거시 MacTray 서비스를 먼저 정리해야 합니다");

  const legacy = page.locator('[data-service-backend="legacy-mactray"]');
  await expect(legacy.getByRole("button", { name: "마이그레이션" })).toBeDisabled();
});

for (const entry of [
  { view: "files", failing: "designate-profile" },
  { view: "files", failing: "publish-profile" },
  { view: "profiles", failing: "publish-profile" },
] as const) {
  test(`${entry.view} hides internal ${entry.failing} details behind the diagnostics message`, async ({ page }) => {
    await page.goto(`/?view=${entry.view}&gallery=1&lang=en&service-fail=${entry.failing}`, { waitUntil: "networkidle" });
    if (entry.view === "profiles") {
      await page.getByRole("button", { name: "Save as", exact: true }).click();
      const dialog = page.getByRole("dialog", { name: "Save as", exact: true });
      await dialog.getByRole("textbox", { name: "New profile name" }).fill("Publish failure copy");
      await dialog.getByRole("button", { name: "Save", exact: true }).click();
      await expect(dialog).toHaveCount(0);
      await page.getByRole("toolbar", { name: "Profile editing actions" }).getByRole("button", { name: "Apply", exact: true }).click();
    } else {
      await page.getByRole("button", { name: "Set as run profile", exact: true }).first().click();
    }

    await expect(page.getByText("The operation failed. Check the diagnostics log for details.", { exact: true })).toBeVisible();
    await expect(page.getByText(/control-center-internal-operation-failed/)).toHaveCount(0);
  });
}

test("a foreign legacy MacType service blocks activation and offers no migration", async ({ page }) => {
  await page.goto("/?view=execution&gallery=1&lang=en&system-service=migration-available&legacy=foreign", { waitUntil: "networkidle" });
  await openServiceDetails(page);

  const openService = page.locator('[data-service-backend="open-source"]');
  await expect(openService.locator('[data-state="legacy-service-migrate"]')).toBeVisible();
  await expect(openService).toContainText("A foreign legacy MacTray service was detected");
  await expect(openService).toContainText("A different service is using the MacType name");
  await expect(openService).not.toContainText("Use Migrate below");
  await expect(openService.locator(".system-injection-action")).toBeDisabled();
  await expect(openService.locator(".service-actions").getByRole("button", { name: "Install service" })).toBeDisabled();
  await expect(openService.locator(".service-actions").getByRole("button", { name: "Start service" })).toBeDisabled();

  const legacy = page.locator('[data-service-backend="legacy-mactray"]');
  await expect(legacy).toBeVisible();
  await expect(legacy.getByRole("button", { name: "Migrate" })).toBeDisabled();
  await expect(legacy.getByRole("button", { name: "Remove legacy service" })).toBeDisabled();
});

test("a verified legacy service funnels activation through Migrate until it is removed", async ({ page }) => {
  await page.goto("/?view=execution&gallery=1&lang=en&system-service=migration-available&legacy=migration-available", { waitUntil: "networkidle" });
  await openServiceDetails(page);

  const openService = page.locator('[data-service-backend="open-source"]');
  await expect(openService.locator('[data-state="legacy-service-migrate"]')).toBeVisible();
  await expect(openService).toContainText("A legacy MacTray service must be resolved first");
  await expect(openService).toContainText("An older MacTray service is installed");
  await expect(openService).not.toContainText("foreign legacy MacTray service");
  await expect(openService).not.toContainText("status could not be verified");
  await expect(openService.locator(".system-injection-action")).toBeDisabled();
  await expect(openService.locator(".service-actions").getByRole("button", { name: "Install service" })).toBeDisabled();
  await expect(openService.locator(".service-actions").getByRole("button", { name: "Start service" })).toBeDisabled();

  const legacy = page.locator('[data-service-backend="legacy-mactray"]');
  await expect(legacy).toContainText("Verified MacTray service");
  await expect(legacy.getByRole("button", { name: "Migrate" })).toBeEnabled();

  await legacy.getByRole("button", { name: "Migrate" }).click();
  await page.getByRole("dialog", { name: "Migrate legacy MacTray?" }).getByRole("button", { name: "Switch now" }).click();
  await expect(page.getByText("Migration to the new service completed.", { exact: true })).toBeVisible();

  await expect(legacy).toContainText("Stopped");
  await expect(openService.getByRole("button", { name: "Stop applying to new apps" })).toBeEnabled();
  await expect(openService.getByRole("button", { name: "Install service" })).toBeDisabled();

  await legacy.getByRole("button", { name: "Remove legacy service" }).click();
  await expect(page.getByText("The legacy service was removed.", { exact: true })).toBeVisible();
  await expect(page.locator('[data-service-backend="legacy-mactray"]')).toHaveCount(0);
});

test.describe("shared internal migration failures show only the localized diagnostics instruction", () => {
  test.describe.configure({ mode: "parallel" });
  for (const skin of gallerySkins) {
    for (const action of ["migrate-from-legacy", "migrate-from-legacy-on-restart"] as const) {
      test(`internal ${action} failures show only the localized diagnostics instruction ${skin}`, async ({ page }) => {
        for (const locale of [
          { lang: "en", title: "Migrate legacy MacTray?", migrate: "Migrate", now: "Switch now", restart: "Switch at next restart", message: "Migration failed. Check the diagnostics log for details." },
          { lang: "ko", title: "레거시 MacTray를 마이그레이션할까요?", migrate: "마이그레이션", now: "지금 전환", restart: "다시 시작할 때 전환", message: "마이그레이션에 실패했습니다. 자세한 내용은 진단 로그를 확인하세요." },
        ]) {
          await page.goto(`/?view=execution&gallery=1&lang=${locale.lang}&skin=${skin}&system-service=migration-available&legacy=migration-available&service-fail=${action}`, { waitUntil: "networkidle" });
          const legacy = await openLegacyControls(page, skin);
          await legacy.getByRole("button", { name: locale.migrate }).click();
          await page.getByRole("dialog", { name: locale.title }).getByRole("button", { name: action === "migrate-from-legacy" ? locale.now : locale.restart }).click();
          await expect(page.getByText(locale.message, { exact: true })).toBeVisible();
          await expect(legacy.getByRole("button", { name: locale.migrate })).toBeFocused();
          await expect(page.getByText(/control-center-internal-operation-failed|broker exit code|strict Ready/)).toHaveCount(0);
        }
      });
    }
  }
});

const legacyRunningQuery = "system-service=migration-available&legacy=migration-available";
const legacyPendingQuery = "system-service=ready&service-runtime=stopped&legacy=migration-available&legacy-restart-pending=1";
const switchNowConsequence = "Switching now removes the old MacType from programs that are already open. File Explorer or another program may close unexpectedly.";
const restartPendingTitle = "Restart Windows to finish switching";
const restartPendingDescription = "The legacy MacTray service keeps working until then. Choose Restart, not Shut down: with fast startup on, shutting down does not complete the switch.";
const restartScheduledMessage = "The new service is installed. Restart Windows to finish switching.";

test.describe("shared legacy switch at the next restart", () => {
  test.describe.configure({ mode: "parallel" });
  for (const skin of gallerySkins) {
    test(`a running legacy service switches at the next restart by default ${skin}`, async ({ page }) => {
      await page.goto(`/?view=execution&gallery=1&lang=en&skin=${skin}&${legacyRunningQuery}`, { waitUntil: "networkidle" });
      const summary = page.locator("[data-service-summary]");
      const migrationTrigger = summary.getByRole("button", { name: "Migrate" });
      await migrationTrigger.click();

      const dialog = page.getByRole("dialog", { name: "Migrate legacy MacTray?" });
      const cancel = dialog.getByRole("button", { name: "Cancel" });
      const switchNow = dialog.getByRole("button", { name: "Switch now" });
      const switchOnRestart = dialog.getByRole("button", { name: "Switch at next restart" });
      await expect(dialog.getByRole("button")).toHaveText(["Cancel", "Switch now", "Switch at next restart"]);
      await expect(switchOnRestart).toHaveClass("button primary");
      await expect(switchNow).toHaveClass("button secondary");
      await expect(switchNow).toHaveAccessibleDescription(switchNowConsequence);
      await expect(dialog.getByText(switchNowConsequence)).toBeInViewport({ ratio: 1 });
      await expect(dialog.getByRole("listitem")).toHaveCount(4);
      await expect(dialog).toContainText("Keeps the legacy service running until Windows restarts, then uses the new service from that restart on.");
      await expect(dialog).not.toContainText("Stops the legacy service");

      await expect(cancel).toBeFocused();
      await page.keyboard.press("Shift+Tab");
      await expect(switchOnRestart).toBeFocused();
      await page.keyboard.press("Shift+Tab");
      await expect(switchNow).toBeFocused();
      await page.keyboard.press("Tab");
      await page.keyboard.press("Tab");
      await expect(cancel).toBeFocused();
      await page.keyboard.press("Escape");
      await expect(dialog).toHaveCount(0);
      await expect(migrationTrigger).toBeFocused();

      await migrationTrigger.click();
      await switchOnRestart.click();
      await expect(page.getByText(restartScheduledMessage, { exact: true })).toBeVisible();
      await expect(page.getByText("Migration to the new service completed.", { exact: true })).toHaveCount(0);
      await expect(summary.getByText(restartPendingTitle, { exact: true }).filter({ visible: true })).toHaveCount(1);
      await expect(migrationTrigger).toHaveCount(0);
      await expect(summary.getByRole("button", { name: "Switch now" })).toBeFocused();
    });

    test(`a pending restart offers only the immediate switch ${skin}`, async ({ page }) => {
      await page.goto(`/?view=execution&gallery=1&lang=en&skin=${skin}&${legacyPendingQuery}`, { waitUntil: "networkidle" });
      const summary = page.locator("[data-service-summary]");
      await expect(summary.getByText(restartPendingTitle, { exact: true }).filter({ visible: true })).toHaveCount(1);
      await expect(summary.getByText(restartPendingDescription, { exact: true }).filter({ visible: true })).toHaveCount(1);
      await expect(summary.getByRole("button")).toHaveText(["Switch now"]);
      await expect(summary.getByRole("button")).toHaveClass("button secondary");
      const systemState = page.locator('[data-kind="system"]');
      if (skin !== "classic") await expect(systemState).toContainText(restartPendingTitle);

      const legacy = await openLegacyControls(page, skin);
      const main = page.locator("main");
      await expect(main).toContainText(restartPendingTitle);
      await expect(main).toContainText(restartPendingDescription);
      await expect(main).not.toContainText("must be resolved first");
      await expect(legacy).toContainText("Running");
      await expect(page.getByRole("button", { name: "Start service", disabled: true })).not.toHaveCount(0);
      await expect(page.getByRole("button", { name: "Start service", disabled: false })).toHaveCount(0);
      if (skin === "console") await expect(systemState.getByRole("switch")).toBeDisabled();
      await expect(page.getByRole("button", { name: "Migrate", exact: true })).toHaveCount(0);
      await expect(page.getByText("Switch at next restart")).toHaveCount(0);

      const detailTrigger = legacy.getByRole("button", { name: "Switch now" });
      await detailTrigger.click();
      const dialog = page.getByRole("dialog", { name: "Migrate legacy MacTray?" });
      await expect(dialog.getByRole("button")).toHaveText(["Cancel", "Switch now"]);
      await expect(dialog).toContainText(switchNowConsequence);
      await expect(dialog).toContainText("Stops the legacy service");
      await expect(dialog).not.toContainText("Keeps the legacy service running");
      await page.keyboard.press("Escape");
      await expect(detailTrigger).toBeFocused();

      await detailTrigger.click();
      await dialog.getByRole("button", { name: "Switch now" }).click();
      await expect(page.getByText("Migration to the new service completed.", { exact: true })).toBeVisible();
      await expect(main).not.toContainText(restartPendingTitle);
      await expect(legacy).toContainText("Stopped");
    });

    test(`designating a run profile while a restart is pending does not offer to start the new service ${skin}`, async ({ page }) => {
      await page.goto(`/?view=files&gallery=1&lang=en&skin=${skin}&${legacyPendingQuery}`, { waitUntil: "networkidle" });
      await page.getByRole("button", { name: "Set as run profile", exact: true }).click();
      await expect(page.getByText(/is now the run profile\. The service will use it when it starts\./)).toBeVisible();
      await expect(page.getByRole("button", { name: "Start the service now" })).toHaveCount(0);
    });

    test(`the legacy switch dialog stays inside the smallest window ${skin}`, async ({ page }) => {
      await page.setViewportSize({ width: defaultWindow.minWidth, height: defaultWindow.minHeight });
      for (const query of [legacyRunningQuery, legacyPendingQuery]) {
        await page.goto(`/?view=execution&gallery=1&lang=en&skin=${skin}&${query}`, { waitUntil: "networkidle" });
        const legacy = await openLegacyControls(page, skin);
        await legacy.getByRole("button").first().click();
        const dialog = page.getByRole("dialog");
        await expect(dialog).toBeInViewport({ ratio: 1 });
        await dialog.getByRole("heading").click({ trial: true });
        await dialog.getByText(switchNowConsequence).click({ trial: true });
        if (skin === "classic") await page.getByRole("button", { name: "Close window" }).click({ trial: true });
      }
    });

    test(`legacy switch choices fit the dialog in every locale ${skin}`, async ({ page }) => {
      for (const locale of galleryLocales) {
        await page.goto(`/?view=execution&gallery=1&lang=${locale.id}&skin=${skin}&${legacyRunningQuery}`, { waitUntil: "networkidle" });
        await page.locator("[data-service-summary]").getByRole("button").click();
        const dialog = page.getByRole("dialog");
        await expect(dialog.getByRole("button")).toHaveCount(3);
        expect(await dialog.evaluate((element) => element.scrollWidth > element.clientWidth), locale.id).toBe(false);
        expect(await overflowingElements(page), locale.id).toEqual([]);
      }
    });

    for (const theme of ["light", "dark"] as const) {
      test(`legacy switch dialog and pending restart are captured in ${skin} ${theme}`, async ({ page }, testInfo) => {
        await page.goto(`/?view=execution&gallery=1&lang=ko&skin=${skin}&theme=${theme}&${legacyRunningQuery}`, { waitUntil: "networkidle" });
        await page.locator("[data-service-summary]").getByRole("button").click();
        const dialog = page.getByRole("dialog");
        await expect(dialog).toBeVisible();
        await page.screenshot({ path: path.join(galleryRoot, `${testInfo.project.name}-legacy-switch-dialog-${skin}-${theme}-ko.png`) });
        await dialog.getByRole("button", { name: "다시 시작할 때 전환" }).click();
        await expect(page.locator("[data-service-summary]").getByText("Windows를 다시 시작하면 전환이 끝납니다", { exact: true }).filter({ visible: true })).toHaveCount(1);
        expect(await overflowingElements(page)).toEqual([]);
        await page.screenshot({ path: path.join(galleryRoot, `${testInfo.project.name}-legacy-restart-pending-${skin}-${theme}-ko.png`), fullPage: true });
      });
    }
  }
});

test("the Console overview confirms the legacy switch and explains the pending restart", async ({ page }, testInfo) => {
  await page.goto(`/?view=overview&gallery=1&lang=en&skin=console&${legacyRunningQuery}`, { waitUntil: "networkidle" });
  const migrationTrigger = page.getByRole("button", { name: "Migrate", exact: true });
  await migrationTrigger.click();
  const dialog = page.getByRole("dialog", { name: "Migrate legacy MacTray?" });
  await page.keyboard.press("Escape");
  await expect(dialog).toHaveCount(0);
  await expect(migrationTrigger).toBeFocused();

  await migrationTrigger.click();
  await dialog.getByRole("button", { name: "Switch at next restart" }).click();
  await expect(page.getByText(restartScheduledMessage, { exact: true })).toBeVisible();
  await expect(page.getByText(restartPendingDescription, { exact: true })).toBeVisible();
  await expect(page.getByRole("button", { name: "Start service" })).toBeDisabled();
  await expect(page.getByRole("button", { name: "Switch now" })).toBeFocused();
  expect(await overflowingElements(page)).toEqual([]);
  await page.screenshot({ path: path.join(galleryRoot, `${testInfo.project.name}-legacy-restart-pending-console-overview-en.png`), fullPage: true });

  await page.goto(`/?view=overview&gallery=1&lang=en&skin=console&${legacyRunningQuery}&service-fail=migrate-from-legacy-on-restart`, { waitUntil: "networkidle" });
  await migrationTrigger.click();
  await dialog.getByRole("button", { name: "Switch at next restart" }).click();
  await expect(page.getByText("Migration failed. Check the diagnostics log for details.", { exact: true })).toBeVisible();
});

test.describe("shared stopped legacy migration explains concrete actions and rollback before it can continue", () => {
  test.describe.configure({ mode: "parallel" });
  for (const skin of gallerySkins) {
    test(`stopped legacy migration explains concrete actions and rollback before it can continue ${skin}`, async ({ page }) => {
      await page.goto(`/?view=execution&gallery=1&lang=en&system-service=migration-available&legacy=migration-available&legacy-state=stopped&skin=${skin}`, { waitUntil: "networkidle" });

      const migrationTrigger = page.locator("[data-service-summary]").getByRole("button", { name: "Migrate" });
      await migrationTrigger.click();

      const dialog = page.getByRole("dialog", { name: "Migrate legacy MacTray?" });
      const cancel = dialog.getByRole("button", { name: "Cancel" });
      const continueMigration = dialog.getByRole("button", { name: "Continue migration" });
      await expect(dialog).toBeVisible();
      await expect(dialog.getByRole("button")).toHaveText(["Cancel", "Continue migration"]);
      await expect(dialog.locator(".migration-confirmation-note")).toHaveCount(0);
      await expect(cancel).toBeFocused();
      await expect(dialog).toContainText("Checks whether another MacType mode must be turned off first");
      await expect(dialog).toContainText("Backs up the current settings and profile before switching");
      await expect(dialog).toContainText("Stops the legacy service");
      await expect(dialog).toContainText("copies the current profile to the new service");
      await expect(dialog).toContainText("installs and starts it");
      await expect(dialog).toContainText("restores the services and profile to their previous state");
      await expect(dialog).not.toContainText(/verif|safe|Ready|digest|smoke|does not remove/i);

      await page.keyboard.press("Shift+Tab");
      await expect(continueMigration).toBeFocused();
      await page.keyboard.press("Tab");
      await expect(cancel).toBeFocused();
      await page.keyboard.press("Escape");
      await expect(dialog).toHaveCount(0);
      await expect(migrationTrigger).toBeFocused();
      await expect(page.getByText("Migration to the new service completed.", { exact: true })).toHaveCount(0);

      await migrationTrigger.click();
      await cancel.click();
      await expect(migrationTrigger).toBeFocused();

      await migrationTrigger.click();
      await continueMigration.click();
      await expect(page.getByText("Migration to the new service completed.", { exact: true })).toBeVisible();
      await expect(migrationTrigger).toHaveCount(0);
    });
  }
});

test("system service path is read-only and can reveal its installed location", async ({ page }) => {
  await page.goto("/?view=execution&gallery=1&lang=ko&system-service=ready", { waitUntil: "networkidle" });
  await openServiceDetails(page);

  const openService = page.locator('[data-service-backend="open-source"]');
  const servicePath = "C:\\Program Files\\MacType Control Center\\Service\\mactype-service.exe";
  await expect(openService.locator("code", { hasText: servicePath })).toBeVisible();
  await expect(openService.getByRole("textbox")).toHaveCount(0);

  const reveal = openService.getByRole("button", { name: "서비스 위치 열기" });
  const bounds = await reveal.boundingBox();
  if (!bounds) throw new Error("The reveal service location button must be visible");
  expect(bounds.width).toBeGreaterThanOrEqual(40);
  expect(bounds.height).toBeGreaterThanOrEqual(40);
  await reveal.click();
  await expect(page.getByText("서비스 파일 위치를 열었습니다.", { exact: true })).toBeVisible();
});

test("an absent service never exposes a binary path or location action", async ({ page }) => {
  await page.goto("/?view=execution&gallery=1&lang=en&system-service=migration-available", { waitUntil: "networkidle" });
  await openServiceDetails(page);

  const openService = page.locator('[data-service-backend="open-source"]');
  await expect(openService).toContainText("Not installed");
  await expect(openService.locator(".service-path")).toHaveCount(0);
  await expect(openService.getByRole("button", { name: "Open service location" })).toHaveCount(0);
});

test.describe("shared the service page keeps its normal state to one summary and one action", () => {
  test.describe.configure({ mode: "parallel" });
  for (const skin of gallerySkins) {
    test(`the service page keeps its normal state to one summary and one action ${skin}`, async ({ page }) => {
      await page.goto(`/?view=execution&gallery=1&lang=en&system-service=ready&skin=${skin}`, { waitUntil: "networkidle" });

      const summary = page.locator("[data-service-summary]");
      await expect(summary).toContainText("Run profile");
      await expect(summary).toContainText("Default.ini");
      await expect(summary).toContainText("Running");
      await expect(summary.getByRole("button", { name: "Stop" })).toBeEnabled();
      await expect(summary.getByRole("button")).toHaveCount(1);
      await expect(page.locator('[data-kind="system"]')).toContainText("System-wide modes");
      await expect(page.locator('[data-kind="autostart"]').getByRole("switch")).toBeEnabled();
      await expect(page.locator('[data-kind="registered"]')).toBeVisible();
      await expect(page.locator('[data-kind="manual"]')).toBeVisible();
    });
  }
});

test("small degraded states stay in Details while failed configuration is actionable", async ({ page }) => {
  await page.goto("/?view=execution&gallery=1&lang=en&system-service=degraded", { waitUntil: "networkidle" });
  const summary = page.locator("[data-service-summary]");
  await expect(summary).toContainText("Running");
  await expect(summary).not.toContainText("Degraded");
  await expect(summary.getByRole("button", { name: "Repair service" })).toHaveCount(0);
  await expect(page.getByText("Could not confirm that MacType is applying", { exact: true })).toBeHidden();
  await openServiceDetails(page);
  await expect(page.locator('[data-service-backend="open-source"]')).toContainText("Degraded");

  await page.goto("/?view=execution&gallery=1&lang=en&system-service=failed", { waitUntil: "networkidle" });
  await expect(summary).toContainText("Service configuration needs repair.");
  await expect(summary.getByRole("button", { name: "Repair service" })).toBeEnabled();
});

test("outdated services upgrade while only failed current services repair", async ({ page }) => {
  await page.goto("/?view=execution&gallery=1&lang=en&system-service=outdated", { waitUntil: "networkidle" });
  const summary = page.locator("[data-service-summary]");
  await expect(summary).toContainText("Update required");
  await expect(summary.getByRole("button", { name: "Upgrade service" })).toBeEnabled();
  await openServiceDetails(page);
  const outdated = page.locator('[data-service-backend="open-source"]');
  await expect(outdated.getByRole("button", { name: "Upgrade service" })).toBeEnabled();
  await expect(outdated.getByRole("button", { name: "Repair service" })).toHaveCount(0);

  await page.goto("/?view=execution&gallery=1&lang=en&system-service=degraded", { waitUntil: "networkidle" });
  await openServiceDetails(page);
  const degraded = page.locator('[data-service-backend="open-source"]');
  await expect(degraded.getByRole("button", { name: "Repair service" })).toHaveCount(0);
  await expect(degraded.getByRole("button", { name: "Upgrade service" })).toHaveCount(0);

  await page.goto("/?view=execution&gallery=1&lang=en&system-service=failed", { waitUntil: "networkidle" });
  await openServiceDetails(page);
  const failed = page.locator('[data-service-backend="open-source"]');
  await expect(failed.getByRole("button", { name: "Repair service" })).toBeEnabled();
  await expect(failed.getByRole("button", { name: "Upgrade service" })).toHaveCount(0);
});

test("a running unverified service remains stoppable without claiming it is inactive", async ({ page }) => {
  await page.goto("/?view=execution&gallery=1&lang=en&system-service=degraded", { waitUntil: "networkidle" });
  await openServiceDetails(page);

  const openService = page.locator('[data-service-backend="open-source"]');
  await expect(openService.getByRole("button", { name: "Stop applying to new apps" })).toBeEnabled();
  await expect(openService).toContainText("Could not confirm that MacType is applying");
  await expect(openService).toContainText("The service is running, but its effect on apps could not be checked. You can still stop it.");
  await expect(openService).not.toContainText("Start it to apply the run profile");
  await openService.getByRole("button", { name: "Stop applying to new apps" }).click();
  await expect(page.getByText("MacType system application is temporarily off.", { exact: true })).toBeVisible();
});

test("a running profile mismatch remains stoppable and identifies the selected profile mismatch", async ({ page }) => {
  await page.goto("/?view=execution&gallery=1&lang=en&system-service=profile-mismatch", { waitUntil: "networkidle" });
  const summary = page.locator("[data-service-summary]");
  await expect(summary).toContainText("Service running with a different profile");
  await expect(summary).toContainText("The service is running with a profile other than the run profile.");
  await expect(summary.getByRole("button", { name: "Stop" })).toBeEnabled();
  await openServiceDetails(page);

  const openService = page.locator('[data-service-backend="open-source"]');
  await expect(openService.getByRole("button", { name: "Stop applying to new apps" })).toBeEnabled();
  await expect(openService).toContainText("Service running with a different profile");
  await expect(openService).toContainText("The service is running with a profile other than the run profile. Setting the run profile again on the Profiles page switches it immediately.");
  await expect(openService).toContainText("Profile mismatch");
  await expect(openService).not.toContainText("or not yet verified");
});

test("AppInit conflict preserves the backend-authorized recovery stop", async ({ page }) => {
  await page.goto("/?view=execution&gallery=1&lang=en&system-service=legacy-conflict&legacy=migration-available&raw-active=1", { waitUntil: "networkidle" });
  const summary = page.locator("[data-service-summary]");
  await expect(summary).toContainText("Service running while AppInit conflicts");
  await expect(summary).toContainText("AppInit mode is also enabled.");
  await expect(summary.getByRole("button", { name: "Stop" })).toBeEnabled();
  await openServiceDetails(page);

  const openService = page.locator('[data-service-backend="open-source"]');
  await expect(openService.getByRole("button", { name: "Stop applying to new apps" })).toBeEnabled();
  await expect(openService).toContainText("Service running while AppInit conflicts");
  await expect(openService).toContainText("AppInit mode is also enabled. Turn it off in your previous MacType setup before changing this service. You can still stop the service.");
  await expect(openService).not.toContainText("MacType system-wide rendering active");
  const statusRow = openService.locator(".detail-list > div").filter({ hasText: "Service status" });
  await expect(statusRow.locator(".warning")).toBeVisible();
  await expect(statusRow.locator(".success")).toHaveCount(0);
  for (const name of ["Install service", "Start service", "Remove service"]) {
    await expect(openService.locator(".service-actions").getByRole("button", { name })).toBeDisabled();
  }
  const legacy = page.locator('[data-service-backend="legacy-mactray"]');
  await expect(legacy.getByRole("button", { name: "Migrate" })).toBeDisabled();
  await expect(legacy.getByRole("button", { name: "Remove legacy service" })).toBeDisabled();
});

test.describe("shared AppInit remains prominent when there is no safe automatic recovery action", () => {
  test.describe.configure({ mode: "parallel" });
  for (const skin of gallerySkins) {
    test(`AppInit remains prominent when there is no safe automatic recovery action ${skin}`, async ({ page }) => {
      await page.goto(`/?view=execution&gallery=1&lang=en&system-service=legacy-conflict&service-runtime=stopped&skin=${skin}`, { waitUntil: "networkidle" });

      const summary = page.locator("[data-service-summary]");
      await expect(summary).toContainText("AppInit registry mode is active, so service installation and startup are blocked.");
      await expect(summary.locator("[data-prominent-exception]")).toHaveAttribute("data-kind", "appinit-conflict");
      await expect(summary.getByRole("button")).toHaveCount(0);
    });
  }
});

test.describe("shared trusted MacTray and autostart conflicts are resolved in the required order", () => {
  test.describe.configure({ mode: "parallel" });
  for (const skin of gallerySkins) {
    test(`trusted MacTray and autostart conflicts are resolved in the required order ${skin}`, async ({ page }) => {
      await page.goto(`/?view=execution&gallery=1&lang=en&system-service=migration-available&legacy-tray=trusted-current&legacy-startup=hkcu-run&skin=${skin}`, { waitUntil: "networkidle" });

      const conflict = page.locator("[data-legacy-tray-conflict]");
      const summaryInstall = page.locator("[data-service-summary]").getByRole("button", { name: "Install service" });
      await expect(conflict).toContainText("Existing MacTray is running");
      await expect(conflict.getByRole("button", { name: "Exit MacTray" })).toBeEnabled();
      await expect(conflict.getByRole("button", { name: "Check again" })).toBeEnabled();
      await expect(conflict.getByRole("button", { name: "Disable MacTray autostart" })).toHaveCount(0);
      await expect(summaryInstall).toHaveCount(0);

      await conflict.getByRole("button", { name: "Exit MacTray" }).click();
      await expect(conflict).toContainText("MacTray autostart must be disabled");
      await expect(conflict.getByRole("button", { name: "Exit MacTray" })).toHaveCount(0);
      await expect(conflict.getByRole("button", { name: "Disable MacTray autostart" })).toBeEnabled();
      await expect(summaryInstall).toHaveCount(0);

      await conflict.getByRole("button", { name: "Disable MacTray autostart" }).click();
      await expect(page.locator("[data-legacy-tray-conflict]")).toHaveCount(0);
      await expect(summaryInstall).toBeEnabled();
    });
  }
});

for (const fixture of [
  ["trusted-other", "MacTray is running in another user session"],
  ["untrusted", "Check this copy of MacTray"],
  ["unknown", "MacTray tray mode status is unavailable"],
] as const) {
  test(`${fixture[0]} MacTray state remains fail-closed without an exit action`, async ({ page }) => {
    await page.goto(`/?view=execution&gallery=1&lang=en&system-service=migration-available&legacy-tray=${fixture[0]}`, { waitUntil: "networkidle" });

    const conflict = page.locator("[data-legacy-tray-conflict]");
    const summaryInstall = page.locator("[data-service-summary]").getByRole("button", { name: "Install service" });
    await expect(conflict).toContainText(fixture[1]);
    await expect(conflict.getByRole("button", { name: "Exit MacTray" })).toHaveCount(0);
    await expect(conflict.getByRole("button", { name: "Check again" })).toBeEnabled();
    await expect(summaryInstall).toHaveCount(0);
  });
}

for (const fixture of [
  ["hkcu-run", "MacTray autostart must be disabled", "Disable MacTray autostart"],
  ["untrusted", "A MacTray autostart entry could not be trusted", null],
  ["unknown", "MacTray autostart status is unavailable", null],
] as const) {
  test(`${fixture[0]} MacTray autostart state is prominent and fail-closed`, async ({ page }) => {
    await page.goto(`/?view=execution&gallery=1&lang=en&system-service=migration-available&legacy-startup=${fixture[0]}`, { waitUntil: "networkidle" });

    const summary = page.locator("[data-service-summary]");
    const conflict = summary.locator("[data-legacy-tray-conflict]");
    await expect(conflict).toContainText(fixture[1]);
    await expect(conflict.getByRole("button", { name: "Check again" })).toBeEnabled();
    await expect(conflict.getByRole("button", { name: "Exit MacTray" })).toHaveCount(0);
    if (fixture[2]) await expect(conflict.getByRole("button", { name: fixture[2] })).toBeEnabled();
    else await expect(conflict.getByRole("button", { name: "Disable MacTray autostart" })).toHaveCount(0);
    await expect(summary.getByRole("button", { name: "Install service" })).toHaveCount(0);
  });
}

test("a running new service with a legacy tray conflict offers only the verified stop", async ({ page }) => {
  await page.goto("/?view=execution&gallery=1&lang=en&system-service=ready&legacy-tray=trusted-current", { waitUntil: "networkidle" });
  const summary = page.locator("[data-service-summary]");
  const conflict = summary.locator("[data-legacy-tray-conflict]");
  await expect(conflict).toContainText("Existing MacTray is running");
  await expect(conflict.getByRole("button", { name: "Check again" })).toBeEnabled();
  await expect(conflict.getByRole("button", { name: "Exit MacTray" })).toBeEnabled();
  await expect(summary.getByRole("button", { name: "Stop" })).toHaveCount(0);
  await openServiceDetails(page);

  const openService = page.locator('[data-service-backend="open-source"]');
  await expect(openService.locator('[data-state="running-legacy-tray-conflict"]')).toBeVisible();
  await expect(openService).toContainText("Service running while MacTray conflicts");
  await expect(openService).not.toContainText("MacType system-wide rendering active");
  await expect(openService.getByRole("button", { name: "Stop applying to new apps" })).toBeEnabled();
  for (const name of ["Install service", "Start service", "Repair service", "Upgrade service", "Remove service"]) {
    const button = openService.locator(".service-actions").getByRole("button", { name });
    if (await button.count()) await expect(button).toBeDisabled();
  }
});

for (const legacyState of ["running", "stopped", "start-pending", "stop-pending", "paused", "unknown", "continue-pending", "pause-pending"] as const) {
  test(`legacy migration requires a stable ${legacyState} service`, async ({ page }, testInfo) => {
    await page.goto(`/?view=execution&gallery=1&lang=en&system-service=migration-available&legacy=migration-available&legacy-state=${legacyState}`, { waitUntil: "networkidle" });
    const summary = page.locator("[data-service-summary]");
    if (legacyState === "running" || legacyState === "stopped") {
      await expect(summary).toContainText("Legacy MacTray was detected.");
      await expect(summary.getByRole("button", { name: "Migrate" })).toBeEnabled();
    } else {
      await expect(summary).toContainText("A legacy MacTray service must be resolved first");
      await expect(summary.getByRole("button")).toHaveCount(0);
    }
    await openServiceDetails(page);

    const migrate = page.locator('[data-service-backend="legacy-mactray"]').getByRole("button", { name: "Migrate" });
    if (legacyState === "running" || legacyState === "stopped") await expect(migrate).toBeEnabled();
    else await expect(migrate).toBeDisabled();
    await page.screenshot({ path: path.join(galleryRoot, `${testInfo.project.name}-execution-detail-legacy-${legacyState}-en.png`), fullPage: true });
  });
}

for (const skin of gallerySkins) {
  test(`${skin} shows a prominent foreign-service notice without unsafe actions`, async ({ page }, testInfo) => {
    await page.goto(`/?view=execution&gallery=1&lang=en&skin=${skin}&system-service=foreign-service`, { waitUntil: "networkidle" });
    const summary = page.locator("[data-service-summary]");
    const notice = summary.locator("[data-prominent-exception]");
    await expect(notice).toHaveAttribute("data-kind", "foreign-service");
    await expect(notice).toBeVisible();
    await expect(notice).toContainText("A service with the same name has a different configuration");
    await expect(summary.getByRole("button")).toHaveCount(0);
    if (skin === "classic") await expect(page.getByText("Manage service", { exact: true })).toBeHidden();
    await page.screenshot({ path: path.join(galleryRoot, `${testInfo.project.name}-${skin}-foreign-service.png`), fullPage: true });
  });

}

test.describe("shared a foreign legacy service and pending removal cannot hide in Details", () => {
  test.describe.configure({ mode: "parallel" });
  for (const skin of gallerySkins) {
    test(`a foreign legacy service and pending removal cannot hide in Details ${skin}`, async ({ page }) => {
      const summary = page.locator("[data-service-summary]");

      await page.goto(`/?view=execution&gallery=1&lang=en&system-service=migration-available&legacy=foreign&skin=${skin}`, { waitUntil: "networkidle" });
      await expect(summary).toContainText("A foreign legacy MacTray service was detected");
      await expect(summary.locator("[data-prominent-exception]")).toHaveAttribute("data-kind", "legacy-service-foreign");
      await expect(summary.getByRole("button")).toHaveCount(0);

      await page.goto(`/?view=execution&gallery=1&lang=en&system-service=delete-pending&skin=${skin}`, { waitUntil: "networkidle" });
      await expect(summary).toContainText("Removal pending");
      await expect(summary.locator("[data-prominent-exception]")).toHaveAttribute("data-kind", "removal-pending");
      await expect(summary.getByRole("button")).toHaveCount(0);
    });
  }
});

const legacyServiceIdentityCases = [
  {
    id: "owned",
    query: "legacy=migration-available",
    kind: "migration",
    title: "Legacy MacTray was detected.",
    description: "An older MacTray service is installed.",
    detailWarning: null,
  },
  {
    id: "foreign",
    query: "legacy=foreign",
    kind: "legacy-service-foreign",
    title: "A foreign legacy MacTray service was detected",
    description: "A different service is using the MacType name",
    detailWarning: "A different service is using the MacType name",
  },
  {
    id: "uncertain",
    query: "legacy=inaccessible",
    kind: "legacy-service-uncertain",
    title: "Legacy MacTray service status could not be verified",
    description: "The existing service could not be identified",
    detailWarning: "The existing service could not be identified",
  },
] as const;

for (const identity of legacyServiceIdentityCases) {
  test(`legacy service ${identity.id} identity has distinct copy`, async ({ page }, testInfo) => {
    await page.goto(`/?view=execution&gallery=1&lang=en&system-service=migration-available&${identity.query}`, { waitUntil: "networkidle" });

    const summary = page.locator("[data-service-summary]");
    await expect(summary).toContainText(identity.title);
    await expect(summary).toContainText(identity.description);
    await expect(summary.locator("[data-prominent-exception]")).toHaveAttribute("data-kind", identity.kind);
    for (const other of legacyServiceIdentityCases.filter((candidate) => candidate.id !== identity.id)) {
      await expect(summary).not.toContainText(other.title);
    }

    await openServiceDetails(page);
    const openService = page.locator('[data-service-backend="open-source"]');
    await expect(openService).toContainText(identity.id === "owned" ? "A legacy MacTray service must be resolved first" : identity.title);
    await expect(openService).toContainText(identity.description);

    const legacy = page.locator('[data-service-backend="legacy-mactray"]');
    if (identity.detailWarning) await expect(legacy).toContainText(identity.detailWarning);
    else {
      await expect(legacy).not.toContainText("A different service is using the MacType name");
      await expect(legacy).not.toContainText("The existing service could not be identified");
    }
    await page.screenshot({
      path: path.join(galleryRoot, `${testInfo.project.name}-execution-detail-legacy-identity-${identity.id}-en.png`),
      fullPage: true,
    });
  });
}

for (const fixture of [
  "ready",
  "degraded",
  "initializing",
  "unknown-health",
  "failed",
  "outdated",
  "profile-mismatch",
  "legacy-conflict",
  "migration-available",
  "foreign-service",
  "inaccessible-service",
  "delete-pending",
]) {
  test(`open service gallery renders ${fixture} without claiming SCM running is ready`, async ({ page }, testInfo) => {
    await page.goto(`/?view=execution&gallery=1&lang=en&system-service=${fixture}`, { waitUntil: "networkidle" });
    await openServiceDetails(page);
    const openService = page.locator('[data-service-backend="open-source"]');
    await expect(openService).toBeVisible();
    if (fixture !== "ready" && fixture !== "legacy-conflict") {
      await expect(page.getByText("MacType system-wide rendering active", { exact: true })).toHaveCount(0);
    }
    if (fixture === "legacy-conflict") {
      const legacy = page.locator('[data-service-backend="legacy-mactray"]');
      await expect(legacy).toContainText("AppInit registry mode is active");
    }
    expect(await overflowingElements(page)).toEqual([]);
    await page.screenshot({ path: path.join(galleryRoot, `${testInfo.project.name}-execution-${fixture}-en.png`), fullPage: true });
  });
}

for (const unstableState of ["start-pending", "stop-pending", "paused", "unknown"]) {
  test(`new service mutations stay disabled while ${unstableState}`, async ({ page }, testInfo) => {
    await page.goto(`/?view=execution&gallery=1&lang=en&system-service=ready&service-runtime=${unstableState}`, { waitUntil: "networkidle" });
    await openServiceDetails(page);

    const mutationButtons = page.locator('[data-service-backend="open-source"] .system-injection-action, [data-service-backend="open-source"] .service-actions button');
    await expect(mutationButtons).not.toHaveCount(0);
    for (const button of await mutationButtons.all()) await expect(button).toBeDisabled();
    await page.screenshot({ path: path.join(galleryRoot, `${testInfo.project.name}-execution-detail-runtime-${unstableState}-en.png`), fullPage: true });
  });
}

for (const fixture of [
  { state: "not-installed", message: "The service package is unavailable" },
  { state: "incomplete", message: "The service package is incomplete" },
  { state: "untrusted", message: "The service package failed verification" },
] as const) {
  test(`service management stays read-only when its service package is ${fixture.state}`, async ({ page }, testInfo) => {
    await page.goto(`/?view=execution&gallery=1&lang=en&system-service=ready&service-package=${fixture.state}`, { waitUntil: "networkidle" });
    await openServiceDetails(page);

    const openService = page.locator('[data-service-backend="open-source"]');
    const notice = openService.locator(`[data-service-package="${fixture.state}"]`);
    await expect(notice).toBeVisible();
    await expect(notice).toContainText(fixture.message);
    const mutationButtons = openService.locator(".system-injection-action, .service-actions button");
    await expect(mutationButtons).not.toHaveCount(0);
    for (const button of await mutationButtons.all()) await expect(button).toBeDisabled();
    expect(await overflowingElements(page)).toEqual([]);
    await page.screenshot({
      path: path.join(galleryRoot, `${testInfo.project.name}-execution-service-package-${fixture.state}-en.png`),
      fullPage: true,
    });
  });
}

test.describe("shared a stopped new service with no alternative offers Start and Remove", () => {
  test.describe.configure({ mode: "parallel" });
  for (const skin of gallerySkins) {
    test(`a stopped new service with no alternative offers Start and Remove ${skin}`, async ({ page }) => {
      await page.goto(`/?view=execution&gallery=1&lang=en&system-service=ready&service-runtime=stopped&skin=${skin}`, { waitUntil: "networkidle" });
      const summary = page.locator("[data-service-summary]");
      await expect(summary).toContainText("Stopped");
      await expect(summary).toHaveAttribute("data-state", "neutral");
      await expect(summary.getByRole("button", { name: "Start service" })).toBeEnabled();
      await expect(summary.getByRole("button", { name: "Remove service" })).toBeEnabled();
      await expect(summary.getByRole("button")).toHaveCount(2);

    });
  }
});

test("a deliberately stopped service reports neutrally instead of claiming degradation", async ({ page }) => {
  await page.goto("/?view=execution&gallery=1&lang=en&system-service=ready&service-runtime=stopped", { waitUntil: "networkidle" });
  await openServiceDetails(page);

  const openService = page.locator('[data-service-backend="open-source"]');
  const statusRow = openService.locator(".detail-list > div").filter({ hasText: "Service status" });
  await expect(statusRow).toContainText("Current installation · Stopped");
  await expect(statusRow).not.toContainText("Not checked");
  await expect(statusRow.locator(".neutral-status")).toBeVisible();
  await expect(statusRow.locator(".warning")).toHaveCount(0);

  const profileRow = openService.locator(".detail-list > div").filter({ hasText: "Profile application status" });
  await expect(profileRow).toContainText("Service is off");
  await expect(profileRow).not.toContainText("mismatch");
  await expect(profileRow.locator(".neutral-status")).toBeVisible();
  await expect(profileRow.locator(".warning")).toHaveCount(0);
});

test("a stopped service surfaces a persisted degradation as a last-run record", async ({ page }) => {
  await page.goto("/?view=execution&gallery=1&lang=en&system-service=degraded&service-runtime=stopped", { waitUntil: "networkidle" });
  const summary = page.locator("[data-service-summary]");
  await expect(summary).toContainText("Stopped");
  await expect(summary.locator(".neutral-status")).toHaveCount(1);
  await openServiceDetails(page);

  const openService = page.locator('[data-service-backend="open-source"]');
  const statusRow = openService.locator(".detail-list > div").filter({ hasText: "Service status" });
  await expect(statusRow).toContainText("Degraded during the last run");
  const profileRow = openService.locator(".detail-list > div").filter({ hasText: "Profile application status" });
  await expect(profileRow).toContainText("Service is off");
});

test("starting with no applied profile applies the bundled default and says so", async ({ page }) => {
  await page.goto("/?view=execution&gallery=1&lang=en&system-service=ready&service-runtime=stopped&profile-unapplied=1", { waitUntil: "networkidle" });
  const summary = page.locator("[data-service-summary]");
  await expect(summary).toContainText("No run profile");

  await openServiceDetails(page);
  await expect(page.locator(".system-injection-control")).toContainText("Starting uses the bundled default profile (Default.ini)");

  await summary.getByRole("button", { name: "Start service" }).click();
  await expect(page.locator(".success-message")).toContainText("the service started with the default profile (Default.ini)");
  await expect(summary).toContainText("Default.ini");
});

test.describe("shared the primary service action disables immediately while its mutation is busy", () => {
  test.describe.configure({ mode: "parallel" });
  for (const skin of gallerySkins) {
    test(`the primary service action disables immediately while its mutation is busy ${skin}`, async ({ page }) => {
      await page.goto(`/?view=execution&gallery=1&lang=en&system-service=ready&service-runtime=stopped&service-delay=750&skin=${skin}`, { waitUntil: "networkidle" });

      const summary = page.locator("[data-service-summary]");
      const start = summary.getByRole("button", { name: "Start service" });
      await expect(start).toBeEnabled();
      await start.click();
      await expect(summary.getByRole("button", { name: "Working…" })).toBeDisabled();
      await expect(summary.getByRole("button", { name: "Stop" })).toBeEnabled();
    });
  }
});

test("service migration gallery remains usable at low window height", async ({ page }, testInfo) => {
  test.skip(testInfo.project.name !== "desktop-1280", "Low-height desktop behavior is width-specific");
  await page.setViewportSize({ width: 1280, height: 420 });
  await page.goto("/?view=execution&gallery=1&lang=en&system-service=migration-available&legacy=migration-available", { waitUntil: "networkidle" });
  await openServiceDetails(page);

  expect(await page.evaluate(() => document.documentElement.scrollHeight - document.documentElement.clientHeight), "The window itself must not scroll").toBe(0);
  expect(await page.locator(".work-area").evaluate((element) => element.scrollHeight > element.clientHeight), "The work area must scroll instead of the document").toBe(true);
  expect(await overflowingElements(page)).toEqual([]);
  const legacy = page.locator('[data-service-backend="legacy-mactray"]');
  await legacy.scrollIntoViewIfNeeded();
  await expect(legacy.getByRole("button", { name: "Migrate" })).toBeEnabled();
  await page.screenshot({ path: path.join(galleryRoot, "desktop-execution-migration-low-height-en.png"), fullPage: true });
});

/* The window is an application surface. Every shell grows from the root flex
   column and every scroll container is positioned, so neither long content nor
   an assistive-only label placed below the fold can lengthen the document. */
test("the Console skin expands service mode rows in place", async ({ page }) => {
  await page.goto("/?view=execution&gallery=1&lang=ko&skin=console&system-service=ready", { waitUntil: "networkidle" });
  const registered = page.locator('.console-mode-row[data-kind="registered"]');
  await expect(page.locator(".console-mode-detail")).toHaveCount(0);
  await registered.getByRole("button", { expanded: false }).click();
  await expect(page.locator(".console-mode-detail")).toHaveCount(1);
  await expect(page.locator(".console-mode-detail")).toContainText("등록");
  await page.locator('.console-mode-row[data-kind="manual"]').getByRole("button", { expanded: false }).click();
  await expect(page.locator(".console-mode-detail .process-picker")).toBeVisible();
});

test("the Fluent skin renders settings cards and toggles the system expander", async ({ page }) => {
  await page.goto("/?view=execution&gallery=1&lang=ko&skin=fluent&system-service=ready", { waitUntil: "networkidle" });
  const system = page.locator('.fluent-card[data-kind="system"]');
  await expect(system).toHaveAttribute("data-expanded", "true");
  await expect(system.locator(".fluent-sub-rows")).toContainText("프로파일 적용 상태");
  await system.locator(".fluent-chev").click();
  await expect(system).toHaveAttribute("data-expanded", "false");
  await expect(page.locator('.fluent-card[data-kind="autostart"] input[role="switch"]')).toBeVisible();
});

test("the Cupertino skin opens a detail page from a disclosure row and returns", async ({ page }) => {
  await page.goto("/?view=execution&gallery=1&lang=ko&skin=cupertino&system-service=ready", { waitUntil: "networkidle" });
  await page.locator('.cupertino-row[data-kind="registered"]').click();
  await expect(page.getByRole("heading", { level: 1, name: "MacType으로 시작할 프로그램" })).toBeVisible();
  await expect(page.locator(".registered-launchers")).toBeVisible();
  await page.locator(".cupertino-back").click();
  await expect(page.getByRole("heading", { level: 1, name: "서비스" })).toBeVisible();
  await expect(page.locator('.cupertino-row[data-kind="system"]')).toBeVisible();
});
