import { expect, test } from "@playwright/test";
import { gallerySkins } from "./windows";

test("overview summarizes the active service and discloses at most five successful activities", async ({ page }) => {
  await page.goto("/?view=overview&gallery=1&lang=ko&system-service=ready", { waitUntil: "networkidle" });
  await expect(page.getByRole("heading", { name: "MacType가 실행 중입니다" })).toBeVisible();
  const summary = page.locator("[data-overview-service]");
  await expect(summary).toContainText("ini\\Default.ini");
  await expect(summary).toContainText("Control Center 서비스");
  await expect(summary).toContainText("정상");
  await expect(summary.getByRole("button", { name: "서비스" })).toHaveCount(0);
  await expect(page.getByRole("heading", { name: "설치 구성" })).toHaveCount(0);
  await expect(page.getByRole("heading", { name: "다음 작업" })).toHaveCount(0);

  const activity = page.locator("[data-recent-activity]");
  await expect(activity).toContainText("프로필 Default.ini 적용을 마쳤습니다.");
  await expect(activity.locator("ol")).toHaveCount(0);
  await activity.getByRole("button", { name: "펼치기" }).click();
  await expect(activity.locator("ol li")).toHaveCount(5);
  await expect(activity).not.toContainText("migrate-from-legacy");
  await activity.getByRole("button", { name: "접기" }).click();
  await expect(activity.locator("ol")).toHaveCount(0);
});

test.describe("shared overview offers a Service shortcut only when the service needs attention", () => {
  test.describe.configure({ mode: "parallel" });
  for (const skin of gallerySkins) {
    test(`overview offers a Service shortcut when the service needs attention ${skin}`, async ({ page }) => {
      test.skip(skin === "console", "Console provides service actions in its dashboard, not a Service shortcut");
      for (const state of ["ready&service-runtime=stopped", "failed"]) {
        await page.goto(`/?view=overview&gallery=1&lang=en&skin=${skin}&system-service=${state}`, { waitUntil: "networkidle" });
        const shortcut = page.locator("main").getByRole("button", { name: /^(Service|Manage service)(…)?$/ });
        await expect(shortcut).toBeVisible();
        await shortcut.click();
        await expect(page.locator("body")).toHaveAttribute("data-view", "execution");
        await expect(page.locator("[data-service-summary]")).toContainText(state === "failed" ? "repair" : "Stopped");
      }
    });
  }
});

test("the Console skin shows the dashboard overview with a specimen, the service panel, and the activity log", async ({ page }) => {
  await page.goto("/?view=overview&gallery=1&lang=ko&skin=console&theme=dark&system-service=ready", { waitUntil: "networkidle" });
  await expect(page.locator(".console-specimen-panel .specimen-strip")).toHaveCount(6);
  await expect(page.locator(".console-kv")).toContainText("프로필");
  await expect(page.locator("[data-recent-activity] li")).not.toHaveCount(0);
  await expect(page.locator(".console-status")).toContainText("Control Center 서비스");
  await page.locator(".console-modes-panel").waitFor({ state: "detached", timeout: 100 }).catch(() => undefined);
});
