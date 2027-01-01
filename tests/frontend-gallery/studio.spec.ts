import { expect, test } from "@playwright/test";

test("the Preview Studio renders a specimen board per source and offers export", async ({ page }, testInfo) => {
  test.skip(testInfo.project.name === "mobile-390", "the studio window is desktop-sized");
  await page.goto("/?window=preview-studio&gallery=1&lang=ko&skin=fluent", { waitUntil: "networkidle" });
  await expect(page.getByTestId("preview-studio")).toBeVisible();
  await expect(page.locator(".studio-board")).toHaveCount(2);
  await expect(page.locator(".studio-board").nth(1).locator(".studio-strip")).toHaveCount(7);
  await expect(page.locator(".studio-board").first()).toContainText("Control Center에서 프로파일을 열면 편집 중인 내용과 저장된 설정을 비교할 수 있습니다.");
  await page.locator(".studio-chip", { hasText: /^36$/ }).click();
  await expect(page.locator(".studio-board").nth(1).locator(".studio-strip")).toHaveCount(8);
  await page.getByRole("button", { name: "PNG로 저장" }).click();
  await expect(page.locator(".studio-export-message")).toContainText("mactype-specimen");
  expect(await page.evaluate(() => window.sessionStorage.getItem("gallery-preview-export"))).toContain(".png");
});
