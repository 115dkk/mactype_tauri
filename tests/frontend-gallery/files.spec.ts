import { expect, test } from "@playwright/test";
import path from "node:path";
import { gallerySkins } from "./windows";
import { galleryRoot, overflowingElements, openServiceDetails, openSharedServiceRow, profileChoice, selectProfileChoice } from "./fixtures";

test("settings files support import, save as, export, reveal, and apply without typing a path", async ({ page }) => {
  const failures: string[] = [];
  page.on("console", (message) => {
    if (message.type() === "error") failures.push(`console: ${message.text()}`);
  });
  page.on("pageerror", (error) => failures.push(`pageerror: ${error.message}`));

  await page.goto("/?view=files&gallery=1&lang=ko", { waitUntil: "networkidle" });
  await expect(page.getByRole("heading", { name: "기존 MacType 설정을 찾았습니다" })).toHaveCount(0);
  await expect(page.locator(".selected-file-summary")).toContainText("ini\\Default.ini");
  await expect(page.getByRole("textbox", { name: /경로|path/i })).toHaveCount(0);

  await page.getByRole("button", { name: "INI 파일 선택" }).click();
  await expect(page.locator('[data-operation="file-settings"]')).toContainText("Community.ini");
  await page.getByRole("button", { name: "다른 이름으로 저장", exact: true }).click();
  const filesDialog = page.getByRole("dialog", { name: "다른 이름으로 저장", exact: true });
  await filesDialog.getByRole("textbox", { name: "새 프로필 이름" }).fill("Gallery copy");
  await filesDialog.getByRole("button", { name: "저장", exact: true }).click();
  await expect(filesDialog).toHaveCount(0);
  await expect(page.locator('[data-operation="file-settings"]')).toContainText("Gallery copy.ini");
  await page.getByRole("button", { name: "파일 위치 열기" }).click();
  await expect(page.locator('[data-operation="file-settings"]')).toContainText("파일 위치를 열었습니다");
  await page.getByRole("button", { name: "내보낼 위치 선택" }).click();
  await expect(page.locator('[data-operation="file-settings"]')).toContainText("내보냈습니다");
  await page.getByRole("button", { name: "실행 프로필로 지정", exact: true }).click();
  await expect(page.locator('[data-operation="file-settings"]')).toContainText("실행 프로필로 지정했습니다. 실행 중인 서비스에 바로 반영했습니다.");

  const horizontalOverflow = await page.evaluate(() => document.documentElement.scrollWidth > document.documentElement.clientWidth);
  expect(horizontalOverflow, "settings-file controls must not have horizontal scrolling").toBe(false);
  expect(failures, failures.join("\n")).toEqual([]);
});

test("settings files use available width for profile paths", async ({ page }, testInfo) => {
  test.skip(testInfo.project.name !== "desktop-1280", "Desktop width proves the selector can use available space.");

  await page.goto("/?view=files&gallery=1&lang=en", { waitUntil: "networkidle" });
  const pretendardCard = page.locator(".profile-card").filter({ hasText: "Pretendard forever" });
  await pretendardCard.locator(".profile-card-select").click();
  await expect(pretendardCard).toHaveAttribute("data-selected", "true");

  const cardPaths = page.locator(".profile-card-select code");
  for (let index = 0; index < await cardPaths.count(); index += 1) {
    const cardMetrics = await cardPaths.nth(index).evaluate((element) => ({
      clientWidth: element.clientWidth,
      scrollWidth: element.scrollWidth,
    }));
    expect(cardMetrics.scrollWidth).toBeLessThanOrEqual(cardMetrics.clientWidth);
  }

  const displayedPath = page.locator(".selected-file-path code");
  const pathMetrics = await displayedPath.evaluate((element) => ({
    clientWidth: element.clientWidth,
    scrollWidth: element.scrollWidth,
  }));
  expect(pathMetrics.scrollWidth).toBeLessThanOrEqual(pathMetrics.clientWidth);
  await page.screenshot({ path: path.join(galleryRoot, `${testInfo.project.name}-settings-files-responsive-path-en.png`), fullPage: true });
});

test.describe("shared writable profiles save to the original and apply by portable identity", () => {
  test.describe.configure({ mode: "parallel" });
  for (const skin of gallerySkins) {
    test(`writable profiles save to the original and apply by portable identity ${skin}`, async ({ page }, testInfo) => {
      await page.goto(`/?view=profiles&gallery=1&lang=en&skin=${skin}`, { waitUntil: "networkidle" });
      await expect(page.locator("main code").filter({ hasText: /Default[.]ini|Review copy/ }).first()).toContainText("Default.ini");

      const setting = page.locator(".setting-row select").first();
      const initial = await setting.inputValue();
      const alternate = await setting.locator("option").evaluateAll(
        (options, current) => options.map((option) => (option as HTMLOptionElement).value).find((value) => value !== current),
        initial,
      );
      if (!alternate) throw new Error("A writable profile setting needs an alternate gallery value");
      await setting.selectOption(alternate);

      const save = page.getByRole("button", { name: "Save", exact: true });
      const apply = page.getByRole("toolbar", { name: "Profile editing actions" }).getByRole("button", { name: "Apply", exact: true });
      const restarted = "Restarted the service on the settings you saved. Apps without MacType, open now or later, get them; reopen apps that already had MacType to switch them over.";
      await expect(save).toBeEnabled();
      await expect(apply).toBeEnabled();
      await expect(apply).toHaveAttribute("title", /^Saves your changes and applies them to the service in one step\./);
      await save.click();
      await expect(page.locator(".profile-message")).toContainText("Saved Default.ini");
      await expect(apply).toBeEnabled();
      await expect(page.getByRole("button", { name: "Set as run profile", exact: true })).toHaveCount(0);
      await apply.click();
      await expect(page.locator(".profile-message")).toContainText(restarted);
      await expect(apply).toBeDisabled();
      await expect(apply).toHaveAttribute("title", "The run profile already has these settings.");

      // One click from an unsaved edit: Apply writes the file and republishes it.
      await setting.selectOption(initial);
      await expect(apply).toBeEnabled();
      await apply.click();
      await expect(page.locator(".profile-message")).toContainText(restarted);
      await expect(save).toBeDisabled();
      await expect(apply).toBeDisabled();

      await page.screenshot({ path: path.join(galleryRoot, `${testInfo.project.name}-${skin}-profile-direct-save-apply-en.png`), fullPage: true });
    });
  }
});

test.describe("shared read-only profiles require Save as before apply", () => {
  test.describe.configure({ mode: "parallel" });
  for (const skin of gallerySkins) {
    test(`read-only profiles require Save as before apply ${skin}`, async ({ page }, testInfo) => {
      await page.goto(`/?view=profiles&gallery=1&lang=en&profile-read-only=1&skin=${skin}`, { waitUntil: "networkidle" });
      await expect(page.locator("main code").filter({ hasText: /Default[.]ini|Review copy/ }).first()).toContainText("Default.ini");
      await expect(page.getByText("The original file cannot be written.", { exact: false })).toBeVisible();

      const setting = page.locator(".setting-row select").first();
      const initial = await setting.inputValue();
      const alternate = await setting.locator("option").evaluateAll(
        (options, current) => options.map((option) => (option as HTMLOptionElement).value).find((value) => value !== current),
        initial,
      );
      if (!alternate) throw new Error("A read-only profile setting needs an alternate gallery value");
      await setting.selectOption(alternate);

      const apply = page.getByRole("toolbar", { name: "Profile editing actions" }).getByRole("button", { name: "Apply", exact: true });
      await expect(page.getByRole("button", { name: "Save", exact: true })).toBeDisabled();
      await expect(apply).toBeDisabled();
      await expect(apply).toHaveAttribute("title", /^The original file cannot be written\./);
      await page.screenshot({ path: path.join(galleryRoot, `${testInfo.project.name}-${skin}-profile-read-only-save-as-required-en.png`), fullPage: true });
      await page.getByRole("button", { name: "Save as", exact: true }).click();
      await page.getByRole("textbox", { name: "New profile name" }).fill(`Review copy ${skin}`);
      await page.getByRole("dialog", { name: "Save as", exact: true }).getByRole("button", { name: "Save", exact: true }).click();

      await expect(page.locator("main code").filter({ hasText: /Default[.]ini|Review copy/ }).first()).toContainText(`Review copy ${skin}.ini`);
      await expect(page.locator(".profile-message")).toContainText(`Saved as Profiles\\Review copy ${skin}.ini`);
      await expect(apply).toBeEnabled();
      await expect(apply).toHaveAttribute("title", /^Saves your changes and sets this profile as the run profile in one step\./);
      await page.screenshot({ path: path.join(galleryRoot, `${testInfo.project.name}-${skin}-profile-read-only-save-as-en.png`), fullPage: true });
    });
  }
});

for (const view of ["files", "profiles"]) {
  test(`${view} Save As validates names, traps focus, and restores its trigger`, async ({ page }, testInfo) => {
    await page.goto(`/?view=${view}&gallery=1&lang=ko`, { waitUntil: "networkidle" });
    const trigger = page.getByRole("button", { name: "다른 이름으로 저장", exact: true });
    await trigger.click();
    const dialog = page.getByRole("dialog", { name: "다른 이름으로 저장", exact: true });
    const name = dialog.getByRole("textbox", { name: "새 프로필 이름", exact: true });
    const submit = dialog.getByRole("button", { name: "저장", exact: true });
    const cancel = dialog.getByRole("button", { name: "취소", exact: true });
    await expect(name).toHaveValue("Default");
    await expect(name).toBeFocused();
    expect(await name.evaluate((element: HTMLInputElement) => [element.selectionStart, element.selectionEnd])).toEqual([0, 7]);
    await expect(submit).toBeEnabled();
    await name.press("Shift+Tab");
    await expect(submit).toBeFocused();
    await submit.press("Tab");
    await expect(name).toBeFocused();
    await name.fill("Recent");
    await expect(dialog).toContainText("같은 이름의 프로필이 이미 있습니다.");
    await expect(name).toHaveAttribute("aria-invalid", "true");
    await expect(name).toHaveAttribute("aria-describedby", "profile-name-dialog-message");
    await expect(submit).toBeDisabled();
    await name.press("Enter");
    await expect(dialog).toBeVisible();
    await name.press("Shift+Tab");
    await expect(cancel).toBeFocused();
    await cancel.press("Tab");
    await expect(name).toBeFocused();
    await name.fill("Bad/name");
    await expect(dialog).toContainText("이름에 쓸 수 없는 문자가 들어 있습니다.");
    await expect(submit).toBeDisabled();
    await name.fill("");
    await expect(dialog.locator('[aria-live="polite"]')).toBeEmpty();
    await expect(submit).toBeDisabled();
    await name.fill("Gallery named profile");
    await expect(name).toHaveAttribute("aria-invalid", "false");
    await expect(name).not.toHaveAttribute("aria-describedby");
    await expect(submit).toBeEnabled();
    expect(await overflowingElements(page)).toEqual([]);
    await page.screenshot({ path: path.join(galleryRoot, `${testInfo.project.name}-${view}-save-as-dialog-ko.png`), fullPage: true });
    await name.press("Escape");
    await expect(dialog).toHaveCount(0);
    await expect(trigger).toBeFocused();
    await trigger.click();
    await cancel.click();
    await expect(dialog).toHaveCount(0);
    await expect(trigger).toBeFocused();
    await trigger.click();
    await name.fill("Gallery named profile");
    await name.press("Enter");
    await expect(dialog).toHaveCount(0);
    await expect(trigger).toBeFocused();
  });
}

test("Save As advances the suggested name past a managed profile collision", async ({ page }) => {
  await page.goto("/?view=files&gallery=1&lang=en", { waitUntil: "networkidle" });
  await page.locator(".profile-card").filter({ hasText: "Recent" }).locator(".profile-card-select").click();
  await page.getByRole("button", { name: "Save as", exact: true }).click();
  const dialog = page.getByRole("dialog", { name: "Save as", exact: true });
  await expect(dialog.getByRole("textbox", { name: "New profile name" })).toHaveValue("Recent (2)");
  await expect(dialog.getByRole("button", { name: "Save", exact: true })).toBeEnabled();
});

test("known legacy-selected profiles open directly without an import detour", async ({ page }, testInfo) => {
  await page.goto("/?view=files&gallery=1&lang=en&fresh=1&profile-runtime-missing=1", { waitUntil: "networkidle" });
  await expect(page.locator(".legacy-import-banner")).toHaveCount(0);
  await expect(page.locator(".selected-file-summary strong")).toHaveText("Editing");
  await expect(page.locator(".selected-file-summary code")).toHaveText("ini\\pretendard forever.ini");
  for (const skin of gallerySkins) {
    await page.evaluate(() => window.localStorage.removeItem("mactype-control-center.recent-profile"));
    await page.goto(`/?view=profiles&gallery=1&lang=en&skin=${skin}&fresh=1&profile-runtime-missing=1`, { waitUntil: "networkidle" });
    await expect(page.locator("main code").filter({ hasText: "pretendard forever.ini" }).first()).toContainText("pretendard forever.ini");
    await page.locator('[data-nav="guided"]').click();
    await expect(page.locator(".guided-start-profile code")).toHaveText("ini\\pretendard forever.ini");
    await page.locator('[data-nav="files"]').click();
    await expect(page.locator('[data-selected="true"]').filter({ hasText: "Pretendard forever" }).first()).toBeVisible();
  }
  await page.goto("/?view=files&gallery=1&lang=en&skin=classic&fresh=1&profile-runtime-missing=1", { waitUntil: "networkidle" });
  await page.screenshot({ path: path.join(galleryRoot, `${testInfo.project.name}-profile-direct-open-en.png`), fullPage: true });
});

test("external legacy-selected profiles require an explicit import", async ({ page }, testInfo) => {
  await page.goto("/?view=files&gallery=1&lang=en&legacy-profile=external", { waitUntil: "networkidle" });
  const banner = page.locator(".legacy-import-banner");
  await expect(banner).toContainText("Existing MacType settings found");
  await expect(banner).toContainText("C:\\Users\\Gallery\\Downloads\\External.ini");
  await page.screenshot({ path: path.join(galleryRoot, `${testInfo.project.name}-profile-external-import-required-en.png`), fullPage: true });
  await banner.getByRole("button", { name: "Import these settings" }).click();
  await expect(banner).toHaveCount(0);
  await expect(page.locator(".selected-file-summary code")).toHaveText("Profiles\\External.ini");
  await expect(page.locator('[data-operation="file-settings"]')).toContainText("Imported External.ini");
  await page.screenshot({ path: path.join(galleryRoot, `${testInfo.project.name}-profile-external-import-en.png`), fullPage: true });
});

test.describe("shared designating a run profile with no service holds the choice until the service page starts it", () => {
  test.describe.configure({ mode: "parallel" });
  for (const skin of gallerySkins) {
    test(`designating a run profile with no service holds the choice until the service page starts it ${skin}`, async ({ page }) => {
      await page.goto(`/?view=files&gallery=1&lang=en&system-service=migration-available&skin=${skin}`, { waitUntil: "networkidle" });
      await page.getByRole("button", { name: "Set as run profile", exact: true }).click();
      await expect(page.getByText(/is now the run profile\. The service will use it when it starts\./)).toBeVisible();
      await expect(page.getByRole("button", { name: "Start the service now" })).toHaveCount(0);

      await page.locator('[data-nav="execution"]').click();
      const summary = page.locator("[data-service-summary]");
      await expect(summary).toContainText("Install service");
      await expect(summary).not.toContainText("Running");
      await summary.getByRole("button", { name: "Install service" }).click();
      await expect(summary).toContainText("Running");
    });
  }
});

test.describe("shared designating a run profile while the service is stopped keeps it stopped and offers one explicit start", () => {
  test.describe.configure({ mode: "parallel" });
  for (const skin of gallerySkins) {
    test(`designating a run profile while the service is stopped keeps it stopped and offers one explicit start ${skin}`, async ({ page }, testInfo) => {
      await page.goto(`/?view=files&gallery=1&lang=ko&system-service=stopped&skin=${skin}`, { waitUntil: "networkidle" });
      const pretendardCard = profileChoice(page, "Pretendard forever");
      await expect(page.locator('[data-applied="true"][data-selected]')).toContainText("Default");
      await selectProfileChoice(page, "Pretendard forever");
      await page.getByRole("button", { name: "실행 프로필로 지정", exact: true }).click();

      const message = page.locator('[data-operation="file-settings"]');
      await expect(message).toContainText("서비스를 시작하면 이 프로필로 실행됩니다.");
      await expect(pretendardCard).toHaveAttribute("data-run-profile", "true");
      await expect(pretendardCard.locator('[data-run-profile="true"]')).toHaveText("실행 프로필");
      const startNow = message.getByRole("button", { name: "지금 서비스 시작" });
      await expect(startNow).toBeVisible();
      await page.screenshot({ path: path.join(galleryRoot, `${testInfo.project.name}-${skin}-run-profile-held-ko.png`), fullPage: true });

      await page.locator('[data-nav="execution"]').click();
      await page.getByRole("button", { name: "상태 새로 고침" }).click();
      const summary = page.locator("[data-service-summary]");
      await expect(summary).toContainText("중지됨");
      await expect(summary).toContainText("실행 프로필");
      await expect(summary).toContainText("pretendard forever.ini");

      // The page remounts on return, so the held designation is repeated before
      // the one explicit start it offers is taken.
      await page.locator('[data-nav="files"]').click();
      await expect(page.locator('[data-applied="true"][data-selected]')).toContainText("Pretendard forever");
      await page.getByRole("button", { name: "실행 프로필로 지정", exact: true }).click();
      await page.locator('[data-operation="file-settings"]').getByRole("button", { name: "지금 서비스 시작" }).click();
      await expect(page.locator('[data-operation="file-settings"]')).toContainText("서비스를 시작했습니다.");
      await expect(page.locator('[data-operation="file-settings"]').getByRole("button", { name: "지금 서비스 시작" })).toHaveCount(0);
      await page.locator('[data-nav="execution"]').click();
      await page.getByRole("button", { name: "상태 새로 고침" }).click();
      await expect(summary).toContainText("실행 중");
      await expect(page.locator('[data-kind="system"]')).toContainText("MacType 시스템 적용 중");
    });
  }
});

test.describe("shared designating a run profile while the service runs switches it live", () => {
  test.describe.configure({ mode: "parallel" });
  for (const skin of gallerySkins) {
    test(`designating a run profile while the service runs switches it live ${skin}`, async ({ page }, testInfo) => {
      await page.goto(`/?view=files&gallery=1&lang=ko&system-service=ready&skin=${skin}`, { waitUntil: "networkidle" });
      const pretendardCard = profileChoice(page, "Pretendard forever");
      await selectProfileChoice(page, "Pretendard forever");
      await page.getByRole("button", { name: "실행 프로필로 지정", exact: true }).click();

      const message = page.locator('[data-operation="file-settings"]');
      await expect(message).toContainText("실행 중인 서비스에 바로 반영했습니다.");
      await expect(message.getByRole("button", { name: "지금 서비스 시작" })).toHaveCount(0);
      await expect(pretendardCard).toHaveAttribute("data-run-profile", "true");
      await page.screenshot({ path: path.join(galleryRoot, `${testInfo.project.name}-${skin}-run-profile-live-ko.png`), fullPage: true });

      await page.locator('[data-nav="execution"]').click();
      await page.getByRole("button", { name: "상태 새로 고침" }).click();
      await expect(page.locator("[data-service-summary]")).toContainText("실행 중");
      await expect(page.locator("[data-service-summary]")).toContainText("pretendard forever.ini");
      await expect(page.locator('[data-kind="system"]')).toContainText("MacType 시스템 적용 중");
    });
  }
});

test("designating a run profile while the service is stopped keeps it stopped and offers one explicit start", async ({ page }, testInfo) => {
  await page.goto("/?view=files&gallery=1&lang=ko&system-service=stopped", { waitUntil: "networkidle" });
  const pretendardCard = page.locator(".profile-card").filter({ hasText: "Pretendard forever" });
  await expect(page.locator('.profile-card[data-run-profile="true"] .profile-card-title strong')).toHaveText("Default");
  await pretendardCard.locator(".profile-card-select").click();
  await page.getByRole("button", { name: "실행 프로필로 지정", exact: true }).click();

  const message = page.locator('[data-operation="file-settings"]');
  await expect(message).toContainText("서비스를 시작하면 이 프로필로 실행됩니다.");
  await expect(pretendardCard).toHaveAttribute("data-run-profile", "true");
  await expect(pretendardCard.locator(".profile-card-badge")).toHaveText("실행 프로필");
  const startNow = message.getByRole("button", { name: "지금 서비스 시작" });
  await expect(startNow).toBeVisible();
  await page.screenshot({ path: path.join(galleryRoot, `${testInfo.project.name}-run-profile-held-ko.png`), fullPage: true });

  const wizardGroup = page.locator(".navigation").getByRole("group", { name: "위자드" });
  await wizardGroup.getByRole("button", { name: "서비스" }).click();
  const summary = page.locator("[data-service-summary]");
  await expect(summary).toContainText("중지됨");
  await expect(summary).toContainText("실행 프로필");
  await expect(summary).toContainText("pretendard forever.ini");
  await openServiceDetails(page);
  await expect(page.getByText("MacType 시스템 적용 꺼짐", { exact: true })).toBeVisible();
  await expect(page.locator(".system-injection-control")).toContainText("실행 프로필(pretendard forever.ini)");

  // The page remounts on return, so the held designation is repeated before
  // the one explicit start it offers is taken.
  await wizardGroup.getByRole("button", { name: "프로필" }).click();
  await expect(page.locator('.profile-card[data-run-profile="true"] .profile-card-title strong')).toHaveText("Pretendard forever");
  await page.getByRole("button", { name: "실행 프로필로 지정", exact: true }).click();
  await page.locator('[data-operation="file-settings"]').getByRole("button", { name: "지금 서비스 시작" }).click();
  await expect(page.locator('[data-operation="file-settings"]')).toContainText("서비스를 시작했습니다.");
  await expect(page.locator('[data-operation="file-settings"]').getByRole("button", { name: "지금 서비스 시작" })).toHaveCount(0);
  await wizardGroup.getByRole("button", { name: "서비스" }).click();
  await expect(summary).toContainText("실행 중");
  await openServiceDetails(page);
  await expect(page.getByText("MacType 시스템 적용 중", { exact: true })).toBeVisible();
});

test("designating a run profile while the service runs switches it live", async ({ page }, testInfo) => {
  await page.goto("/?view=files&gallery=1&lang=ko&system-service=ready", { waitUntil: "networkidle" });
  const pretendardCard = page.locator(".profile-card").filter({ hasText: "Pretendard forever" });
  await pretendardCard.locator(".profile-card-select").click();
  await page.getByRole("button", { name: "실행 프로필로 지정", exact: true }).click();

  const message = page.locator('[data-operation="file-settings"]');
  await expect(message).toContainText("실행 중인 서비스에 바로 반영했습니다.");
  await expect(message.getByRole("button", { name: "지금 서비스 시작" })).toHaveCount(0);
  await expect(pretendardCard).toHaveAttribute("data-run-profile", "true");
  await page.screenshot({ path: path.join(galleryRoot, `${testInfo.project.name}-run-profile-live-ko.png`), fullPage: true });

  await page.locator(".navigation").getByRole("group", { name: "위자드" }).getByRole("button", { name: "서비스" }).click();
  await expect(page.locator("[data-service-summary]")).toContainText("실행 중");
  await expect(page.locator("[data-service-summary]")).toContainText("pretendard forever.ini");
  await openServiceDetails(page);
  await expect(page.getByText("MacType 시스템 적용 중", { exact: true })).toBeVisible();
});

test("settings files prefer the most recently worked profile", async ({ page }) => {
  const recent = "C:\\Users\\Gallery\\AppData\\Local\\MacType\\ControlCenter\\profiles\\Recent.ini";
  await page.addInitScript(({ key, value }) => window.localStorage.setItem(key, value), {
    key: "mactype-control-center.recent-profile",
    value: recent,
  });
  await page.goto("/?view=files&gallery=1&lang=ko&fresh=1", { waitUntil: "networkidle" });
  await expect(page.locator('.profile-card[data-selected="true"] .profile-card-title strong')).toHaveText("Recent");
  await expect(page.locator(".selected-file-summary code")).toHaveText("Profiles\\Recent.ini");
});

test("settings files fall back to the applied profile", async ({ page }) => {
  await page.goto("/?view=files&gallery=1&lang=ko&fresh=1", { waitUntil: "networkidle" });
  await expect(page.locator('.profile-card[data-selected="true"] .profile-card-title strong')).toHaveText("Default");
  await expect(page.locator(".selected-file-summary code")).toHaveText("ini\\Default.ini");
});

test("settings files do not claim the already applied legacy profile is different", async ({ page }) => {
  await page.goto("/?view=files&gallery=1&lang=ko&legacy-applied=1", { waitUntil: "networkidle" });
  await expect(page.locator(".legacy-import-banner")).toHaveCount(0);
});

/* Deleting a personal profile. Every skin puts the action on each personal
   profile's card or row, whichever profile is open. Every locator goes by role
   and accessible name, or by the data attributes all four skins put on a
   profile choice, so a skin that lost the action fails here. */
const recentDeletedMessage = "Recent.ini을(를) 휴지통으로 옮겼습니다.";

test.describe("settings files delete personal profiles", () => {
  test.describe.configure({ mode: "parallel" });
  for (const skin of gallerySkins) {
    test(`settings files move a personal profile to the Recycle Bin after a confirmation that starts on Cancel ${skin}`, async ({ page }) => {
      await page.goto(`/?view=files&gallery=1&lang=ko&skin=${skin}`, { waitUntil: "networkidle" });
      const choices = page.locator("[data-applied][data-selected]");
      await expect(choices).toHaveCount(3);
      await expect(profileChoice(page, "Recent")).toHaveCount(1);

      const deleteActions = page.getByRole("button", { name: / 삭제$/ });
      // Only the personal profile offers deletion, even while Default is the open
      // document: the one delete action on the page is Recent's.
      await expect(profileChoice(page, "Default")).toHaveAttribute("data-selected", "true");
      await expect(deleteActions).toHaveCount(1);
      await expect(deleteActions.first()).toHaveAccessibleName("Recent 삭제");
      const deleteRecent = page.getByRole("button", { name: "Recent 삭제", exact: true });
      await expect(deleteRecent).toBeEnabled();

      await deleteRecent.click();
      const dialog = page.getByRole("alertdialog", { name: "Recent 프로필을 삭제합니다.", exact: true });
      await expect(dialog).toBeVisible();
      await expect(dialog.getByRole("button", { name: "취소", exact: true })).toBeFocused();
      // The question and its two answers, with no explanation under them.
      await expect(dialog.getByRole("heading", { name: "Recent 프로필을 삭제합니다.", exact: true })).toBeVisible();
      await expect(dialog.getByRole("button")).toHaveText(["취소", "확인"]);
      await expect(dialog.locator("p")).toHaveCount(0);
      await page.keyboard.press("Escape");
      await expect(dialog).toHaveCount(0);
      await expect(deleteRecent).toBeFocused();
      await expect(choices).toHaveCount(3);

      await deleteRecent.click();
      await dialog.getByRole("button", { name: "확인", exact: true }).click();
      await expect(dialog).toHaveCount(0);
      await expect(choices).toHaveCount(2);
      await expect(profileChoice(page, "Recent")).toHaveCount(0);
      await expect(page.locator('[data-operation="file-settings"]')).toContainText(recentDeletedMessage);
      await expect(profileChoice(page, "Default")).toHaveAttribute("data-selected", "true");
      await expect(deleteActions).toHaveCount(0);
      expect(await overflowingElements(page)).toEqual([]);
    });

    test(`settings files keep the run profile's delete action disabled and say why ${skin}`, async ({ page }) => {
      await page.goto(`/?view=files&gallery=1&lang=ko&skin=${skin}`, { waitUntil: "networkidle" });
      const deleteRecent = page.getByRole("button", { name: "Recent 삭제", exact: true });
      const recent = await selectProfileChoice(page, "Recent");
      await expect(recent).toHaveAttribute("data-applied", "false");
      await expect(deleteRecent).toBeEnabled();
      await expect(deleteRecent).not.toHaveAttribute("title");

      await page.getByRole("button", { name: "실행 프로필로 지정", exact: true }).click();
      await expect(recent).toHaveAttribute("data-applied", "true");
      await expect(recent).toContainText("실행 프로필");
      await expect(deleteRecent).toBeDisabled();
      await expect(deleteRecent).toHaveAttribute("title", "실행 프로필은 삭제할 수 없습니다. 다른 프로필을 먼저 실행 프로필로 지정하세요.");
    });

    test(`settings files open the run profile in place of a deleted open profile ${skin}`, async ({ page }) => {
      await page.goto(`/?view=files&gallery=1&lang=ko&skin=${skin}`, { waitUntil: "networkidle" });
      const choices = page.locator("[data-applied][data-selected]");
      const deleteRecent = page.getByRole("button", { name: "Recent 삭제", exact: true });
      const dialog = page.getByRole("alertdialog", { name: "Recent 프로필을 삭제합니다.", exact: true });
      await selectProfileChoice(page, "Recent");
      await deleteRecent.click();
      // Deleting the open profile asks the same bare question.
      await expect(dialog.getByRole("heading", { name: "Recent 프로필을 삭제합니다.", exact: true })).toBeVisible();
      await expect(dialog.locator("p")).toHaveCount(0);
      await dialog.getByRole("button", { name: "확인", exact: true }).click();

      await expect(dialog).toHaveCount(0);
      await expect(choices).toHaveCount(2);
      await expect(profileChoice(page, "Default")).toHaveAttribute("data-selected", "true");
      await expect(page.locator('[data-operation="file-settings"]')).toContainText(recentDeletedMessage);
    });
  }

  for (const skin of ["classic", "fluent"] as const) {
    test(`settings files keep a profile whose deletion failed and report it on the page ${skin}`, async ({ page }) => {
      await page.goto(`/?view=files&gallery=1&lang=ko&profile-delete-fail=1&skin=${skin}`, { waitUntil: "networkidle" });
      const choices = page.locator("[data-applied][data-selected]");
      await selectProfileChoice(page, "Recent");

      await page.getByRole("button", { name: "Recent 삭제", exact: true }).click();
      const dialog = page.getByRole("alertdialog", { name: "Recent 프로필을 삭제합니다.", exact: true });
      await dialog.getByRole("button", { name: "확인", exact: true }).click();

      await expect(dialog).toHaveCount(0);
      await expect(page.locator(".inline-error")).toContainText("Gallery recycle failed.");
      await expect(choices).toHaveCount(3);
      await expect(profileChoice(page, "Recent")).toHaveAttribute("data-selected", "true");
    });
  }
});

test("settings files present profile cards with thumbnails, apply ownership, and a tuner hand-off", async ({ page }, testInfo) => {
  await page.goto("/?view=files&gallery=1&lang=ko", { waitUntil: "networkidle" });

  const cards = page.locator(".profile-card");
  await expect(cards).toHaveCount(3);
  await expect(page.locator(".profile-card-thumb img")).toHaveCount(3);
  await expect(page.locator(".profile-card-thumb img").first()).toHaveAttribute("src", /^data:image\/svg\+xml/);

  const appliedCard = page.locator('.profile-card[data-applied="true"]');
  await expect(appliedCard).toHaveCount(1);
  await expect(appliedCard.locator(".profile-card-title strong")).toHaveText("Default");
  await expect(appliedCard.locator(".profile-card-badge")).toHaveText("실행 프로필");

  const pretendardCard = cards.filter({ hasText: "Pretendard forever" });
  await pretendardCard.locator(".profile-card-select").click();
  await expect(pretendardCard).toHaveAttribute("data-selected", "true");
  await expect(page.locator(".selected-file-summary code")).toHaveText("ini\\pretendard forever.ini");

  const details = page.locator("details.file-details");
  await expect(details.locator("summary")).toContainText("파일 상세");
  await expect(details.locator("summary")).toContainText("UTF-8 · CRLF");
  await expect(details.locator(".detail-list")).toBeHidden();
  await details.locator("summary").click();
  await expect(details.locator(".detail-list")).toBeVisible();
  await expect(details).toContainText("문자 인코딩");

  await page.getByRole("button", { name: "실행 프로필로 지정", exact: true }).click();
  await expect(page.locator('[data-operation="file-settings"]')).toContainText("실행 프로필로 지정했습니다");
  await expect(appliedCard).toHaveCount(1);
  await expect(appliedCard.locator(".profile-card-title strong")).toHaveText("Pretendard forever");

  expect(await overflowingElements(page)).toEqual([]);
  await page.screenshot({ path: path.join(galleryRoot, `${testInfo.project.name}-profile-card-selector-ko.png`), fullPage: true });

  const editInTuner = page.getByRole("button", { name: "튜너에서 편집" });
  await expect(editInTuner).toHaveCount(3);
  await editInTuner.first().click();
  await expect(page.locator("body")).toHaveAttribute("data-view", "profiles");
  await expect(page.locator("body")).toHaveAttribute("data-profile-mode", "all");
});


test.describe("shared file hand-off and execution targets", () => {
  test.describe.configure({ mode: "parallel" });
  for (const skin of gallerySkins) {
    test(`profile selection hands the selected document to the tuner ${skin}`, async ({ page }) => {
      await page.goto(`/?view=files&gallery=1&lang=en&skin=${skin}`, { waitUntil: "networkidle" });
      const choice = await selectProfileChoice(page, "Pretendard forever");
      const localEdit = choice.getByRole("button", { name: "Edit in Tuner" });
      if (await localEdit.count()) await localEdit.click();
      else await page.getByRole("button", { name: "Edit in Tuner" }).click();
      await expect(page.locator("body")).toHaveAttribute("data-view", "profiles");
      await expect(page.locator("body")).toHaveAttribute("data-profile-mode", "all");
      await expect(page.locator("main code").first()).toContainText("pretendard forever.ini");
    });

    test(`service rows register, launch, remove, and toggle autostart ${skin}`, async ({ page }) => {
      await page.goto(`/?view=execution&gallery=1&lang=en&skin=${skin}&system-service=ready`, { waitUntil: "networkidle" });
      const autostart = page.locator('[data-kind="autostart"]').getByRole("switch");
      await autostart.check();
      await expect(autostart).toBeChecked();
      await openSharedServiceRow(page, "manual");
      await page.getByRole("radio", { name: /notepad[.]exe/ }).first().check();
      await page.getByRole("button", { name: "Register in tray" }).click();
      await page.getByRole("button", { name: "Run with MacType", exact: true }).click();
      await expect(page.locator(".success-message")).toContainText("4242");
      if (skin === "cupertino") await page.locator("main").getByRole("button", { name: "Service", exact: true }).click();
      await expect(autostart).toBeChecked();
      await openSharedServiceRow(page, "registered");
      await expect(page.locator(".registered-launchers li code")).toContainText("notepad.exe");
      await page.locator(".registered-launchers").getByRole("button", { name: "Launch registered apps" }).click();
      await expect(page.locator(".success-message")).toContainText("1");
      await page.locator(".registered-launchers li").getByRole("button").click();
      await expect(page.locator(".registered-launchers li")).toHaveCount(0);
    });
  }
});

/* Every skin renders every view in both themes without horizontal overflow,
   keeps the shared navigation and preference controls, and persists through
   a reload. The classic skin stays the default so the locale gallery above
   keeps proving the shipped layout. */
