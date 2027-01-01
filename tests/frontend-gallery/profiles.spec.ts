import { expect, test } from "@playwright/test";
import fs from "node:fs";
import path from "node:path";
import { galleryLocales, gallerySkins } from "./windows";
import { galleryRoot, overflowingElements } from "./fixtures";
import { installRuntimeFaults, runtimeFaultSnapshot } from "./runtimeFaults";

test("structured number drafts accept signed replacements and always reach the backend once valid", async ({ page }) => {
  await installRuntimeFaults(page, { view: "profiles", structuredNumbers: true });
  await page.goto("/?lang=ko", { waitUntil: "networkidle" });
  const replace = async (field: import("@playwright/test").Locator, text: string) => {
    await field.press("Control+a");
    if (text) await field.pressSequentially(text);
    else await field.press("Backspace");
    await field.press("Tab");
  };
  const calls = async (name: string) => (await runtimeFaultSnapshot(page)).calls.filter(call => call.command === `update_profile_${name}`);
  await page.getByRole("button", { name: "글꼴별 설정" }).click();
  const weights = page.locator(".individual-row input");
  await replace(weights.nth(2), "-5");
  expect(await weights.nth(2).inputValue()).toBe("-5");
  const weightCalls = await calls("individuals");
  expect(weightCalls.map(call => call.args.entries)).toEqual([[{ fontFace: "Segoe UI", values: [1, 2, -5, 333, null, 1] }]]);
  await weights.nth(3).press("End");
  await weights.nth(3).press("Backspace");
  await weights.nth(3).press("Backspace");
  await weights.nth(3).press("Tab");
  expect((await calls("individuals")).at(-1)?.args.entries).toEqual([{ fontFace: "Segoe UI", values: [1, 2, -5, 3, null, 1] }]);
  await replace(weights.nth(2), "");
  await replace(weights.nth(4), "-6");
  expect((await calls("individuals")).at(-1)?.args.entries).toEqual([{ fontFace: "Segoe UI", values: [1, 2, null, 3, -6, 1] }]);
  await page.getByRole("button", { name: "고급·실험" }).click();
  const offset = page.locator(".advanced-grid input").first();
  await replace(offset, "-5");
  expect(await offset.inputValue()).toBe("-5");
  const offsetCalls = await calls("advanced");
  expect(offsetCalls).toHaveLength(1);
  expect(offsetCalls[0].args.advanced).toMatchObject({ shadow: { offsetX: -5 }, lcdFilterWeight: [999, 77, 86, 77, 8] });
  const vectors = page.locator(".vector-grid");
  await replace(vectors.first().locator("input").first(), "125");
  await replace(vectors.last().locator("input").nth(4), "-7");
  await replace(offset, "");
  expect((await calls("advanced")).at(-1)?.args.advanced).toMatchObject({
    shadow: { offsetX: 0 }, lcdFilterWeight: [125, 77, 86, 77, 8], pixelLayout: [-21, 0, 0, 0, -7, 0],
  });
});

test.describe("shared profile editor categories and collections remain interactive", () => {
  test.describe.configure({ mode: "parallel" });
  for (const skin of gallerySkins) {
    test(`profile editor categories and collections remain interactive ${skin}`, async ({ page }, testInfo) => {
      const failures: string[] = [];
      page.on("console", (message) => {
        if (message.type() === "error") failures.push(`console: ${message.text()}`);
      });
      page.on("pageerror", (error) => failures.push(`pageerror: ${error.message}`));

      await page.goto(`/?view=profiles&gallery=1&lang=ko&profile-unapplied=1&skin=${skin}`, { waitUntil: "networkidle" });
      const undo = page.getByRole("button", { name: "되돌리기", exact: true });
      const redo = page.getByRole("button", { name: "다시 하기", exact: true });
      const discard = page.getByRole("button", { name: "변경 취소", exact: true });
      await expect(undo).toBeDisabled();
      const firstSelect = page.locator(".setting-row select").first();
      const initialOption = await firstSelect.inputValue();
      const nextOption = await firstSelect.locator("option").evaluateAll((options, current) => options.map((option) => (option as HTMLOptionElement).value).find((value) => value !== current), initialOption);
      if (!nextOption) throw new Error("The first profile setting must expose an alternate option");
      await firstSelect.selectOption(nextOption);
      await expect(undo).toBeEnabled();
      await undo.click();
      await expect(redo).toBeEnabled();
      await redo.click();
      // No run profile is set, so Apply stays available as the way to make this
      // document the run profile, before and after a plain save.
      const apply = page.getByRole("toolbar", { name: "프로필 편집 작업" }).getByRole("button", { name: "적용", exact: true });
      await expect(apply).toBeEnabled();
      await page.getByRole("button", { name: "저장", exact: true }).click();
      await expect(page.locator(".profile-message")).toContainText("저장했습니다");
      await expect(apply).toBeEnabled();
      await page.getByRole("button", { name: "다른 이름으로 저장", exact: true }).click();
      const copyDialog = page.getByRole("dialog", { name: "다른 이름으로 저장", exact: true });
      await copyDialog.getByRole("textbox", { name: "새 프로필 이름" }).fill(`Gallery edited copy ${skin}`);
      await copyDialog.getByRole("button", { name: "저장", exact: true }).click();
      await expect(copyDialog).toHaveCount(0);
      await expect(apply).toBeEnabled();
      await apply.click();
      await expect(page.locator(".profile-message")).toContainText("실행 프로필로 지정했습니다");
      await expect(apply).toBeDisabled();
      await firstSelect.selectOption(initialOption);
      await expect(discard).toBeEnabled();
      await discard.click();
      await expect(discard).toBeDisabled();
      await firstSelect.selectOption(initialOption);
      await page.getByRole("button", { name: "저장", exact: true }).click();
      await expect(page.locator(".profile-message")).toContainText("저장했습니다");
      await expect(discard).toBeDisabled();

      // The default stack renders the sample once, because a second sample group
      // would claim the height the settings form needs. Wide layouts dock the
      // preview beside the form; narrower ones keep a bottom panel that no longer
      // grows into the form.
      await expect(page.locator(".preview-strip img")).toHaveCount(1);
      const previewResizer = page.getByRole("separator", { name: "프리뷰 영역 높이 조절" });
      const docked = await page.locator(".settings-workspace").getAttribute("data-preview-docked") === "true";
      if (docked) {
        await expect(previewResizer).toHaveCount(0);
        const formBox = await page.locator(".settings-form").boundingBox();
        const panelBox = await page.locator(".preview-panel").boundingBox();
        if (!formBox || !panelBox) throw new Error("The docked layout must show both columns");
        expect(panelBox.x, "the docked preview sits beside the form, not under it").toBeGreaterThanOrEqual(formBox.x + formBox.width - 1);
      } else {
        const settledHeight = Number(await previewResizer.getAttribute("aria-valuenow"));
        expect(settledHeight, "footer control must stay visible").toBeGreaterThanOrEqual(220);
        expect(settledHeight, "the panel must not grow past its default").toBeLessThanOrEqual(300);
        await previewResizer.press("End");
        const maximumHeight = Number(await previewResizer.getAttribute("aria-valuenow"));
        await previewResizer.press("ArrowDown");
        await expect(previewResizer).toHaveAttribute("aria-valuenow", String(Math.max(128, maximumHeight - 16)));
        await previewResizer.press("Home");
        await expect(previewResizer).toHaveAttribute("aria-valuenow", "128");
        await previewResizer.press("End");
      }

      await page.getByRole("button", { name: "LCD·픽셀 배열" }).click();
      await expect(page.locator("main").getByRole("button", { name: "LCD·픽셀 배열", exact: true })).toBeVisible();
      await expect(page.getByText("빨강 채널 튜닝", { exact: true })).toBeVisible();

      await page.getByRole("button", { name: "고급·실험" }).click();
      await expect(page.getByText("DirectWrite 감마", { exact: true })).toBeVisible();
      const shadow = page.getByRole("group", { name: "글자 그림자" });
      await shadow.getByRole("checkbox").check();
      await shadow.getByRole("spinbutton", { name: "가로 위치" }).fill("-2");
      await shadow.getByRole("spinbutton", { name: "세로 위치" }).fill("3");
      const lcdWeights = page.getByRole("group", { name: "사용자 지정 LCD 필터 가중치" });
      await lcdWeights.getByRole("checkbox").check();
      await expect(lcdWeights.getByRole("spinbutton")).toHaveCount(5);
      const pixelLayout = page.getByRole("group", { name: "사용자 지정 픽셀 배열" });
      await pixelLayout.getByRole("checkbox").check();
      await expect(pixelLayout.getByRole("spinbutton")).toHaveCount(6);
      const substitutionsBefore = await page.getByRole("combobox", { name: "원본 글꼴" }).count();
      await page.getByRole("button", { name: "글꼴 대체 추가" }).click();
      await expect(page.getByRole("combobox", { name: "원본 글꼴" })).toHaveCount(substitutionsBefore + 1);

      await page.getByRole("button", { name: "글꼴별 설정" }).click();
      await page.getByRole("combobox", { name: "설치된 글꼴 선택" }).selectOption("Arial");
      await expect(page.locator(".individual-row > strong").filter({ hasText: "Arial" })).toBeVisible();

      await page.getByRole("button", { name: "포함·제외" }).click();
      await page.getByRole("combobox", { name: "제외 글꼴 · 목록에 글꼴 추가" }).selectOption("Calibri");
      await expect(page.locator(".list-editor li > code").filter({ hasText: "Calibri" })).toBeVisible();
      await expect(page.getByText("제외 프로그램", { exact: true })).toBeVisible();
      await expect(page.getByText("DLL로 앱 제외", { exact: true })).toBeVisible();
      await expect(page.getByText("글꼴 대체 제외 모듈", { exact: true })).toBeVisible();
      await expect(page.getByRole("img", { name: "현재 설정의 글자 렌더링 프리뷰" })).toHaveAttribute("data-dark", "false");
      await page.getByRole("button", { name: "색 반전" }).click();
      await expect(page.getByRole("img", { name: "현재 설정의 글자 렌더링 프리뷰" })).toHaveAttribute("data-dark", "true");
      const horizontalOverflow = await page.evaluate(() => document.documentElement.scrollWidth > document.documentElement.clientWidth);
      expect(horizontalOverflow, "interactive profile editor must not have horizontal scrolling").toBe(false);
      expect(failures, failures.join("\n")).toEqual([]);
    });
  }
});

test.describe("shared structured list editors add typed entries, reject duplicates, and suggest running processes", () => {
  test.describe.configure({ mode: "parallel" });
  for (const skin of gallerySkins) {
    test(`structured list editors add typed entries, reject duplicates, and suggest running processes ${skin}`, async ({ page }, testInfo) => {
      await page.goto(`/?view=profiles&gallery=1&lang=ko&skin=${skin}`, { waitUntil: "networkidle" });
      await page.getByRole("button", { name: "포함·제외" }).click();

      const excludePrograms = page.locator(".list-editor").filter({ hasText: "제외 프로그램" });
      const entryInput = excludePrograms.getByRole("combobox", { name: "제외 프로그램 · 추가" });
      await expect(excludePrograms.locator("li > code").filter({ hasText: "fontview.exe" })).toBeVisible();

      await entryInput.fill("notepad.exe");
      await entryInput.press("Enter");
      await expect(excludePrograms.locator("li > code").filter({ hasText: "notepad.exe" })).toBeVisible();
      await expect(entryInput).toHaveValue("");

      await entryInput.fill("NOTEPAD.EXE");
      await excludePrograms.getByRole("button", { name: "제외 프로그램 · 추가" }).click();
      await expect(excludePrograms.getByText("NOTEPAD.EXE은(는) 이미 목록에 있습니다.", { exact: true })).toBeVisible();
      await expect(excludePrograms.locator("li")).toHaveCount(2);

      await excludePrograms.getByRole("button", { name: "notepad.exe 제거" }).click();
      await expect(excludePrograms.locator("li")).toHaveCount(1);
      await expect(excludePrograms.getByText("이미 목록에 있습니다", { exact: false })).toHaveCount(0);

      await expect(entryInput).toHaveAttribute("list", "list-process-suggestions");
      await expect(page.locator("#list-process-suggestions option[value='code.exe']")).toHaveCount(1);

      const unloadDlls = page.locator(".list-editor").filter({ hasText: "DLL로 앱 제외" });
      await expect(unloadDlls.getByText("아직 항목이 없습니다.", { exact: true })).toBeVisible();

      expect(await overflowingElements(page)).toEqual([]);
      await page.screenshot({ path: path.join(galleryRoot, `${testInfo.project.name}-${skin}-profile-list-editors-ko.png`), fullPage: true });
    });
  }
});

test.describe("shared selected-games mode offers a game picker and all-games mode leads to the exclusion list", () => {
  test.describe.configure({ mode: "parallel" });
  for (const skin of gallerySkins) {
    test(`selected-games mode offers a game picker and all-games mode leads to the exclusion list ${skin}`, async ({ page }, testInfo) => {
      test.skip(testInfo.project.name !== "desktop-1280", "The picker is exercised at one width");
      await page.goto(`/?view=profiles&gallery=1&lang=ko&skin=${skin}`, { waitUntil: "networkidle" });
      await page.getByRole("button", { name: "고급·실험" }).click();
      const mode = page.locator("#unity_font_hook");
      await expect(mode).toBeVisible();

      await mode.selectOption("1");
      const picker = page.getByTestId("unity-game-picker");
      await expect(picker).toBeVisible();
      await expect(picker.getByText("아직 선택한 게임이 없습니다.", { exact: false })).toBeVisible();
      await picker.getByRole("checkbox", { name: /^notepad\.exe/ }).check();
      await expect(picker.locator(".unity-games-list li > code").filter({ hasText: "notepad.exe" })).toBeVisible();
      await expect(picker.getByRole("checkbox", { name: /^notepad\.exe/ })).toBeChecked();
      await picker.getByRole("button", { name: "notepad.exe 제거" }).click();
      await expect(picker.locator(".unity-games-list li")).toHaveCount(0);
      const typed = picker.getByRole("textbox", { name: "추가" });
      await typed.fill("Game.exe");
      await typed.press("Enter");
      await expect(picker.locator(".unity-games-list li > code").filter({ hasText: "Game.exe" })).toBeVisible();
      await expect(typed).toHaveValue("");
      expect(await overflowingElements(page)).toEqual([]);
      await page.screenshot({ path: path.join(galleryRoot, `${testInfo.project.name}-${skin}-unity-selected-games-ko.png`), fullPage: true });

      await mode.selectOption("3");
      await expect(picker).toHaveCount(0);
      await page.getByRole("button", { name: "제외 목록 열기" }).click();
      const excluded = page.locator(".list-editor[data-kind='unityExcludeGames']");
      await expect(excluded).toBeVisible();
      await expect(excluded.getByRole("combobox", { name: "제외할 Unity 게임 · 추가" })).toBeFocused();
      await expect(page.locator(".list-editor").filter({ hasText: "적용할 Unity 게임" })).toHaveCount(0);
    });
  }
});

test.describe("shared settings navigation restores the legacy Wizard and Tuner hierarchy", () => {
  test.describe.configure({ mode: "parallel" });
  for (const skin of gallerySkins) {
    test(`settings navigation restores the legacy Wizard and Tuner hierarchy ${skin}`, async ({ page }, testInfo) => {
      await page.goto(`/?view=overview&gallery=1&lang=ko&skin=${skin}`, { waitUntil: "networkidle" });

      await expect(page.locator("[data-nav]")).toHaveCount(6);
      await expect(page.locator("[data-nav]")).toHaveText(["개요", "프로필", "서비스", "단계별 설정", "전체 설정", "진단"]);
      await page.locator('[data-nav="guided"]').click();
      await expect(page.locator("body")).toHaveAttribute("data-profile-mode", "guided");
      await expect(page.getByRole("heading", { level: 1, name: "단계별 설정" })).toBeVisible();
      expect(await page.locator("body").innerText()).not.toContain("마법사");
      await expect(page.locator("main button[data-selected]")).toHaveCount(9);
      await expect(page.locator("main").getByRole("button", { name: "고급·실험" })).toHaveCount(0);
      await expect(page.getByRole("toolbar", { name: "프로필 편집 작업" })).toHaveCount(0);
      const settingsForm = page.locator(".settings-form");

      await expect(page.locator("main").getByRole("button", { name: "시작", exact: true })).toBeVisible();
      await expect(page.locator(".guided-start-card")).toBeVisible();
      await expect(page.locator(".guided-start-profile code")).toBeVisible();
      await expect(page.locator(".guided-start-font select")).toBeVisible();
      await expect(page.getByRole("button", { name: "이전" })).toHaveCount(0);
      await page.screenshot({ path: path.join(galleryRoot, `${testInfo.project.name}-${skin}-guided-start-ko.png`), fullPage: true });

      await page.getByRole("button", { name: "진행" }).click();
      await expect(page.locator("main").getByRole("button", { name: "기본 렌더링", exact: true })).toBeVisible();
      await expect(page.getByRole("button", { name: "이전" })).toBeVisible();
      expect(await page.locator(".guided-choice").getByRole("radio").count()).toBeGreaterThanOrEqual(3);
      await expect(page.locator(".setting-actions")).toHaveCount(0);
      await expect(page.getByRole("button", { name: "단계 기본값 복원" })).toBeVisible();
      expect(await settingsForm.evaluate((element) => element.scrollWidth > element.clientWidth), "Guided settings must not have internal horizontal scrolling").toBe(false);
      // The generic overflow gate skips anything inside an overflow-hidden
      // ancestor, so the workspace column needs its own window-bounds check: a
      // wide control in the preview toolbar used to inflate the column past the
      // right edge, clipping the step body instead of scrolling.
      for (const selector of [".settings-form", ".preview-panel", ".guided-step-tools"]) {
        const bounds = await page.locator(selector).first().evaluate((element) => {
          const rect = element.getBoundingClientRect();
          return { left: Math.round(rect.left), right: Math.round(rect.right), viewport: document.documentElement.clientWidth };
        });
        expect(bounds.right, `${selector} must stay inside the window`).toBeLessThanOrEqual(bounds.viewport + 1);
        expect(bounds.left, `${selector} must not start off the left edge`).toBeGreaterThanOrEqual(-1);
      }
      await page.screenshot({ path: path.join(galleryRoot, `${testInfo.project.name}-${skin}-guided-rendering-ko.png`), fullPage: true });

      await page.getByRole("button", { name: "진행" }).click();
      await expect(page.locator("main").getByRole("button", { name: "글꼴 품질", exact: true })).toBeVisible();
      await expect(page.locator(".guided-scale-words").first()).toContainText("가늘게");

      // Restored legacy Tuner screen: bold and italic together, previewed as
      // bold, italic, and bold italic lines of the same pangram.
      await page.getByRole("button", { name: "진행" }).click();
      await expect(page.locator("main").getByRole("button", { name: "굵게·기울임", exact: true })).toBeVisible();
      const guidedLabels = page.locator(".guided-label label");
      await expect(guidedLabels.nth(0)).toHaveText("굵은 글자 굵기");
      await expect(guidedLabels.nth(1)).toHaveText("굵게 처리 방식");
      await expect(guidedLabels.nth(2)).toHaveText("기울임 정도");
      await expect(page.locator(".preview-strip")).toHaveCount(3);
      await expect(page.locator(".preview-strip figcaption")).toHaveText(["굵게", "기울임", "굵은 기울임"]);
      await page.screenshot({ path: path.join(galleryRoot, `${testInfo.project.name}-${skin}-guided-bold-italic-ko.png`), fullPage: true });

      // Restored legacy Tuner screen: contrast then gamma sliders before the mode.
      // The step is titled by what it does, not by the core setting it carries.
      await page.locator("main").getByRole("button", { name: "밝기와 대비" }).click();
      await expect(page.locator("main").getByRole("button", { name: "밝기와 대비", exact: true })).toBeVisible();
      await expect(guidedLabels.nth(0)).toHaveText("대비");
      await expect(guidedLabels.nth(1)).toHaveText("감마 값");
      await expect(guidedLabels.nth(2)).toHaveText("감마 방식");

      // LCD screen gains the RGB text tuning and compares the current method
      // against the red, green, and blue channels without clipping line four.
      await page.locator("main").getByRole("button", { name: "LCD 배열과 색조" }).click();
      await expect(page.locator("main").getByRole("button", { name: "LCD 배열과 색조", exact: true })).toBeVisible();
      await expect(guidedLabels.nth(2)).toHaveText("빨강 채널 튜닝");
      await expect(page.locator(".preview-strip")).toHaveCount(4);
      await expect(page.locator(".preview-strip figcaption")).toHaveText(["현재 방식", "R", "G", "B"]);
      // Four lines scroll inside the stack instead of stretching the panel into
      // the step body, so line four is reachable and the step keeps its room. A
      // desktop window docks the guided preview beside the step rather than under it.
      await page.locator(".preview-strip").last().scrollIntoViewIfNeeded();
      await expect(page.locator(".preview-strip").last()).toBeInViewport();
      const stepBox = await page.locator(".guided-step-content").boundingBox();
      if (!stepBox) throw new Error("The guided step body must stay visible");
      expect(stepBox.height, "the step body keeps its room beside the four-line stack").toBeGreaterThanOrEqual(240);
      if (testInfo.project.name === "desktop-1280") {
        await expect(page.locator(".settings-workspace")).toHaveAttribute("data-preview-docked", "true");
        await expect(page.getByRole("separator", { name: "프리뷰 영역 높이 조절" })).toHaveCount(0);
      }
      await page.screenshot({ path: path.join(galleryRoot, `${testInfo.project.name}-${skin}-guided-lcd-channels-ko.png`), fullPage: true });

      await page.locator("main").getByRole("button", { name: "힌팅" }).click();
      await expect(page.locator("main").getByRole("button", { name: "힌팅", exact: true })).toBeVisible();
      await page.locator("main").getByRole("button", { name: "실행 프로필 지정", exact: true }).click();
      await expect(page.getByRole("button", { name: "진행" })).toHaveCount(0);
      await expect(page.locator(".guided-apply-card").getByRole("button", { name: "적용", exact: true })).toBeDisabled();
      await expect(page.getByRole("button", { name: "다른 이름으로 저장", exact: true })).toBeEnabled();
      await page.screenshot({ path: path.join(galleryRoot, `${testInfo.project.name}-${skin}-guided-apply-ko.png`), fullPage: true });

      await page.locator('[data-nav="all"]').click();
      await expect(page.locator("body")).toHaveAttribute("data-profile-mode", "all");
      await expect(page.getByRole("heading", { level: 1, name: "전체 설정" })).toBeVisible();
      await expect(page.locator("main button[data-selected]")).toHaveCount(6);
      expect(await settingsForm.evaluate((element) => element.scrollWidth > element.clientWidth), "Tuner settings must not have internal horizontal scrolling").toBe(false);
      await expect(page.getByRole("checkbox", { name: "고급 설정 표시" })).toHaveCount(0);

      await page.locator('[data-nav="files"]').click();
      await expect(page.locator("body")).toHaveAttribute("data-view", "files");
      await expect(page.getByRole("heading", { level: 1, name: "프로필" })).toBeVisible();
      await page.locator('[data-nav="execution"]').click();
      await expect(page.locator("body")).toHaveAttribute("data-view", "execution");
    });
  }
});

for (const skin of gallerySkins) {
  for (const locale of galleryLocales) {
    test(`all settings edits, saves, and discards process policies ${skin} ${locale.id}`, async ({ page }, testInfo) => {
      const messages = JSON.parse(fs.readFileSync(path.resolve(__dirname, `../../control-center/src/i18n/${locale.id}.json`), "utf8"));
      await page.goto(`/?view=profiles&gallery=1&lang=${locale.id}&skin=${skin}`, { waitUntil: "networkidle" });
      await expect(page.locator("html")).toHaveAttribute("data-skin", skin);
      await expect(page.locator("html")).toHaveAttribute("dir", locale.direction);

      const save = page.getByRole("button", { name: messages["profiles.save"], exact: true });
      const discard = page.getByRole("button", { name: messages["profiles.discard"], exact: true });
      for (const id of ["hook_child_processes", "skip_console_processes"]) {
        const control = page.getByRole("switch", { name: messages[`settings.${id}.label`], exact: true });
        const row = page.locator(".setting-row").filter({ has: control });
        await expect(control).toHaveAttribute("id", id);
        await expect(control).toBeVisible();
        await expect(control).toBeEnabled();
        await expect(control).not.toBeChecked();
        await expect(save).toBeDisabled();

        await control.check();
        await expect(control).toBeChecked();
        await expect(row.locator(".dirty-mark")).toBeVisible();
        await expect(save).toBeEnabled();
        await save.click();
        await expect(control).toBeChecked();
        await expect(row.locator(".dirty-mark")).toHaveCount(0);
        await expect(save).toBeDisabled();

        // Discard must restore the saved value, not the initial default.
        await control.uncheck();
        await expect(row.locator(".dirty-mark")).toBeVisible();
        await expect(discard).toBeEnabled();
        await discard.click();
        await expect(control).toBeChecked();
        await expect(row.locator(".dirty-mark")).toHaveCount(0);
        await expect(save).toBeDisabled();
      }

      const consoleRow = page.locator(".setting-row").filter({ has: page.locator("#skip_console_processes") });
      await consoleRow.scrollIntoViewIfNeeded();
      await consoleRow.locator("label[for='skip_console_processes']").hover();
      const hint = consoleRow.getByRole("tooltip");
      await expect(hint).toHaveAttribute("data-open", "true");
      await expect(hint).toContainText(messages["settings.skip_console_processes.description"]);
      await expect.poll(() => overflowingElements(page)).toEqual([]);
      await page.screenshot({ path: path.join(galleryRoot, `${testInfo.project.name}-process-policies-${skin}-${locale.id}.png`), fullPage: true });
    });
  }
}

test.describe("shared bold substitution method follows the substitution choice and its mappings", () => {
  test.describe.configure({ mode: "parallel" });
  for (const skin of gallerySkins) {
    test(`bold substitution method follows the substitution choice and its mappings ${skin}`, async ({ page }, testInfo) => {
      await page.goto(`/?view=profiles&gallery=1&lang=ko&skin=${skin}`, { waitUntil: "networkidle" });

      // With substitution off, the bold method exists nowhere a settings list renders.
      await expect(page.locator("#font_substitutes")).toBeVisible();
      await expect(page.locator("#font_substitute_bold_mode")).toHaveCount(0);
      // Search results follow the same rule; the narrow Cupertino layout has no settings search.
      const search = page.getByRole("searchbox", { name: "설정 검색", exact: true });
      if (await search.isVisible()) {
        await search.fill("글꼴 대체");
        await expect(page.locator("#font_substitutes")).toBeVisible();
        await expect(page.locator("#font_substitute_bold_mode")).toHaveCount(0);
        await search.fill("");
      }

      await page.locator('[data-nav="guided"]').click();
      await expect(page.locator("body")).toHaveAttribute("data-profile-mode", "guided");
      await page.locator("main").getByRole("button", { name: "글꼴 대체" }).click();
      const boldMode = page.getByRole("group", { name: "굵은 글꼴 대체법", exact: true });
      const pairs = page.getByRole("group", { name: "굵은 글꼴 쌍", exact: true });
      await expect(boldMode).toHaveCount(0);
      await expect(pairs).toHaveCount(0);

      // Choosing substitution discloses the method at its automatic default.
      await page.getByRole("radio", { name: "안전한 대체", exact: true }).check();
      await expect(boldMode).toBeVisible();
      await expect(boldMode.getByRole("radio", { name: "같은 글꼴에서 자동 선택", exact: true })).toBeChecked();
      await expect(page.getByRole("note").filter({ hasText: "같은 글꼴의 Bold 글꼴을 자동으로 고릅니다." })).toBeVisible();
      await expect(pairs).toHaveCount(0);

      // Explicit pairs start empty until a mapping names a replacement family.
      await boldMode.getByRole("radio", { name: "선택한 글꼴 쌍으로 대체", exact: true }).check();
      await expect(page.getByRole("note").filter({ hasText: "없음이면 굵게 그리지 않습니다." })).toBeVisible();
      await expect(pairs).toBeVisible();
      await expect(pairs.getByRole("note")).toHaveText("글꼴 대체 매핑을 먼저 추가하세요.");
      await page.getByRole("button", { name: "글꼴 대체 추가" }).click();
      const replacement = await page.getByRole("combobox", { name: "대체 글꼴", exact: true }).last().inputValue();
      const boldSelect = pairs.getByRole("combobox", { name: "굵은 대체 글꼴", exact: true });
      await expect(pairs.locator(".font-substitution-source")).toHaveCount(1);
      await expect(pairs.locator(".font-substitution-source")).toHaveText(replacement);
      await expect(pairs.locator(".font-substitution-source")).toHaveAttribute("aria-label", "대체 글꼴");
      await expect(pairs.getByRole("button")).toHaveCount(0);
      await expect(boldSelect).toHaveCount(1);
      await expect(boldSelect).toHaveValue("");
      await expect(boldSelect.locator("option:checked")).toHaveText("없음");
      await expect.poll(() => overflowingElements(page)).toEqual([]);
      await page.screenshot({ path: path.join(galleryRoot, `${testInfo.project.name}-${skin}-guided-bold-pairs-ko.png`), fullPage: true });

      // None is a valid relation: the profile saves with the pair unassigned.
      await page.locator("main").getByRole("button", { name: "실행 프로필 지정", exact: true }).click();
      const guidedSave = page.locator(".guided-apply-card").getByRole("button", { name: "프로필 저장", exact: true });
      await expect(guidedSave).toBeEnabled();
      await guidedSave.click();
      await expect(guidedSave).toBeDisabled();
      await expect(page.locator(".guided-apply-card p[data-dirty]")).toHaveAttribute("data-dirty", "false");

      // Assigning a bold family writes the pair and dirties the profile.
      await page.locator("main").getByRole("button", { name: "글꼴 대체" }).click();
      const boldFamily = replacement === "Arial" ? "Calibri" : "Arial";
      await boldSelect.selectOption(boldFamily);
      await expect(boldSelect).toHaveValue(boldFamily);
      await page.locator("main").getByRole("button", { name: "실행 프로필 지정", exact: true }).click();
      await expect(guidedSave).toBeEnabled();

      // All settings shows the method in the basic group and the same pair
      // editor under the mapping list of the advanced group.
      await page.locator('[data-nav="all"]').click();
      await expect(page.locator("body")).toHaveAttribute("data-profile-mode", "all");
      await expect(page.locator("#font_substitute_bold_mode")).toHaveValue("3");
      await page.getByRole("button", { name: "고급·실험" }).click();
      const mappings = page.getByRole("group", { name: "글꼴 대체 매핑", exact: true });
      const allPairs = page.getByRole("group", { name: "굵은 글꼴 쌍", exact: true });
      await expect(allPairs).toBeVisible();
      const mappingsBox = await mappings.boundingBox();
      const pairsBox = await allPairs.boundingBox();
      if (!mappingsBox || !pairsBox) throw new Error("Both substitution editors must render");
      expect(pairsBox.y, "the pair editor sits under the mapping list").toBeGreaterThanOrEqual(mappingsBox.y + mappingsBox.height - 1);
      await expect(allPairs.locator(".font-substitution-source")).toHaveText(replacement);
      const allBoldSelect = allPairs.getByRole("combobox", { name: "굵은 대체 글꼴", exact: true });
      await expect(allBoldSelect).toHaveValue(boldFamily);
      const save = page.getByRole("button", { name: "저장", exact: true });
      await expect(save).toBeEnabled();
      await expect.poll(() => overflowingElements(page)).toEqual([]);
      await page.screenshot({ path: path.join(galleryRoot, `${testInfo.project.name}-${skin}-all-bold-pairs-ko.png`), fullPage: true });

      // Choosing None again removes the pair; the document still saves.
      await allBoldSelect.selectOption("");
      await expect(allBoldSelect).toHaveValue("");
      await save.click();
      await expect(save).toBeDisabled();
      await expect(allBoldSelect).toHaveValue("");

      // Turning substitution off hides the method and the pair editor again.
      await page.getByRole("button", { name: "기본 설정" }).click();
      await page.locator("#font_substitutes").selectOption("0");
      await expect(page.locator("#font_substitute_bold_mode")).toHaveCount(0);
      await page.getByRole("button", { name: "고급·실험" }).click();
      await expect(allPairs).toHaveCount(0);
    });
  }
});

test.describe("shared guided step undo, redo, and discard stay scoped to the current step", () => {
  test.describe.configure({ mode: "parallel" });
  for (const skin of gallerySkins) {
    test(`guided step undo, redo, and discard stay scoped to the current step ${skin}`, async ({ page }) => {
      await page.goto(`/?view=profiles&gallery=1&lang=ko&skin=${skin}`, { waitUntil: "networkidle" });
      await page.locator('[data-nav="guided"]').click();
      await expect(page.locator("body")).toHaveAttribute("data-profile-mode", "guided");

      const undoStep = page.getByRole("button", { name: "되돌리기", exact: true });
      const redoStep = page.getByRole("button", { name: "다시 하기", exact: true });
      const discardStep = page.getByRole("button", { name: "단계 변경 취소", exact: true });

      // Steps without schema settings (start, substitution, apply) expose no step tools.
      await expect(page.getByRole("toolbar", { name: "단계 편집 작업" })).toHaveCount(0);
      await page.locator("main").getByRole("button", { name: "글꼴 대체" }).click();
      await expect(page.getByRole("toolbar", { name: "단계 편집 작업" })).toHaveCount(0);

      await page.locator("main").getByRole("button", { name: "글꼴 품질" }).click();
      const weightValue = page.locator("#normal_weight-value");
      await expect(undoStep).toBeDisabled();
      await expect(redoStep).toBeDisabled();
      await expect(discardStep).toBeDisabled();

      await weightValue.fill("24");
      await weightValue.press("Enter");
      await expect(weightValue).toHaveValue("24");
      await expect(discardStep).toBeEnabled();

      await undoStep.click();
      await expect(weightValue).toHaveValue("0");
      await expect(undoStep).toBeDisabled();
      await redoStep.click();
      await expect(weightValue).toHaveValue("24");
      await expect(redoStep).toBeDisabled();

      // Ctrl+Z / Ctrl+Y drive the same step-scoped history from the keyboard.
      await expect(undoStep).toBeEnabled();
      await page.keyboard.press("Control+z");
      await expect(weightValue).toHaveValue("0");
      await expect(redoStep).toBeEnabled();
      await page.keyboard.press("Control+y");
      await expect(weightValue).toHaveValue("24");

      // The brightness step starts with an empty history even though the quality
      // step recorded edits, and its discard leaves the quality step untouched.
      await page.locator("main").getByRole("button", { name: "밝기와 대비" }).click();
      const contrastValue = page.locator("#contrast-value");
      await expect(undoStep).toBeDisabled();
      await expect(redoStep).toBeDisabled();
      await expect(discardStep).toBeDisabled();

      await contrastValue.fill("2");
      await contrastValue.press("Enter");
      await expect(contrastValue).toHaveValue("2");
      await discardStep.click();
      await expect(contrastValue).toHaveValue("1");
      await expect(discardStep).toBeDisabled();

      // The step discard itself is one more undoable step edit.
      await undoStep.click();
      await expect(contrastValue).toHaveValue("2");

      await page.locator("main").getByRole("button", { name: "글꼴 품질" }).click();
      await expect(weightValue).toHaveValue("24");
      await expect(undoStep).toBeEnabled();
      await expect(discardStep).toBeEnabled();
    });
  }
});

test("slider drags and exact number edits create one undo revision per interaction", async ({ page }, testInfo) => {
  await page.goto("/?view=profiles&gallery=1&lang=ko", { waitUntil: "networkidle" });
  await page.getByRole("button", { name: "글자 모양", exact: true }).click();

  const weightRow = page.locator(".setting-row").filter({ hasText: "일반 글자 굵기" });
  const weightSlider = weightRow.locator('input[type="range"]');
  const exactWeight = weightRow.locator('input[type="number"]');
  const undo = page.getByRole("button", { name: "되돌리기", exact: true });
  const redo = page.getByRole("button", { name: "다시 하기", exact: true });
  await expect(weightSlider).toHaveCount(1);
  await expect(exactWeight).toHaveValue("0");
  const shapeLayout = await page.locator(".settings-form").evaluate((element) => ({ clientWidth: element.clientWidth, scrollWidth: element.scrollWidth }));
  expect(shapeLayout.scrollWidth, "slider rows must fit without hidden horizontal overflow").toBeLessThanOrEqual(shapeLayout.clientWidth);
  const resetBounds = await weightRow.getByRole("button", { name: /기본값 복원/ }).boundingBox();
  const formBounds = await page.locator(".settings-form").boundingBox();
  if (!resetBounds || !formBounds) throw new Error("Slider reset button and settings form must be visible");
  expect(resetBounds.x + resetBounds.width, "slider reset button must remain inside the visible settings form").toBeLessThanOrEqual(formBounds.x + formBounds.width + 1);
  await page.screenshot({ path: path.join(galleryRoot, `${testInfo.project.name}-profile-exact-input-ko.png`), fullPage: true });

  const sliderBox = await weightSlider.boundingBox();
  if (!sliderBox) throw new Error("Normal weight slider must be visible");
  const y = sliderBox.y + sliderBox.height / 2;
  await page.mouse.move(sliderBox.x + sliderBox.width / 2, y);
  await page.mouse.down();
  await page.mouse.move(sliderBox.x + sliderBox.width * 0.75, y, { steps: 12 });
  await page.mouse.up();

  const draggedValue = await exactWeight.inputValue();
  expect(Number(draggedValue)).toBeGreaterThan(0);
  await undo.click();
  await expect(exactWeight).toHaveValue("0");
  await redo.click();
  await expect(exactWeight).toHaveValue(draggedValue);

  await exactWeight.focus();
  await exactWeight.fill("6");
  await exactWeight.fill("64");
  await exactWeight.press("Tab");
  await expect(exactWeight).toHaveValue("64");
  await undo.click();
  await expect(exactWeight).toHaveValue(draggedValue);

  await exactWeight.focus();
  await exactWeight.fill("6");
  await exactWeight.fill("12");
  await undo.click();
  await expect(exactWeight).toHaveValue(draggedValue);

  await page.getByRole("button", { name: "고급·실험", exact: true }).click();
  const cacheRow = page.locator(".setting-row").filter({ hasText: "글꼴 캐시 개수" });
  const cacheValue = cacheRow.locator('input[type="number"]');
  await expect(cacheRow.locator('input[type="range"]')).toHaveCount(0);
  await expect(cacheValue).toHaveValue("64");
  await cacheValue.fill("128");
  await cacheValue.fill("256");
  await cacheValue.press("Enter");
  await undo.click();
  await expect(cacheValue).toHaveValue("64");
});

test("continuous number-wheel changes preview immediately but commit one undo revision", async ({ page }) => {
  await page.goto("/?view=profiles&gallery=1&lang=ko&preview-delay=20", { waitUntil: "networkidle" });
  await page.getByRole("button", { name: "글자 모양", exact: true }).click();

  const weightRow = page.locator(".setting-row").filter({ hasText: "일반 글자 굵기" });
  const exactWeight = weightRow.locator('input[type="number"]');
  const undo = page.getByRole("button", { name: "되돌리기", exact: true });
  await expect(exactWeight).toHaveValue("0");
  await expect(page.locator(".preview-strip img")).toHaveCount(1);
  await exactWeight.focus();
  await page.evaluate(() => window.sessionStorage.setItem("gallery-preview-started", "0"));

  const requestCounts = await exactWeight.evaluate(async (input: HTMLInputElement) => {
    const counts: number[] = [];
    for (let index = 0; index < 6; index += 1) {
      input.stepUp();
      input.dispatchEvent(new InputEvent("input", { bubbles: true, inputType: "insertText" }));
      await new Promise((resolve) => window.setTimeout(resolve, 10));
      counts.push(Number(window.sessionStorage.getItem("gallery-preview-started") ?? "0"));
    }
    return counts;
  });

  expect(requestCounts.some((count) => count > 0), "preview rendering must begin before continuous wheel input ends").toBe(true);
  await expect(exactWeight).toHaveValue("6");
  await expect(undo).toBeDisabled();

  await exactWeight.press("Tab");
  await expect(undo).toBeEnabled();
  await undo.click();
  await expect(exactWeight).toHaveValue("0");
  await expect(undo).toBeDisabled();
});

test.describe("shared field revert restores the saved value while default restore and profile-wide reset use core defaults", () => {
  test.describe.configure({ mode: "parallel" });
  for (const skin of gallerySkins) {
    test(`field revert restores the saved value while default restore and profile-wide reset use core defaults ${skin}`, async ({ page }) => {
      await page.goto(`/?view=profiles&gallery=1&lang=ko&skin=${skin}`, { waitUntil: "networkidle" });
      await page.getByRole("button", { name: "글자 모양", exact: true }).click();

      const weightRow = page.locator(".setting-row").filter({ hasText: "일반 글자 굵기" });
      const exactWeight = weightRow.locator('input[type="number"]');
      const revert = weightRow.getByRole("button", { name: /저장된 값으로 되돌리기/ });
      const restoreDefault = weightRow.getByRole("button", { name: /기본값 복원/ });

      // Clean profile: nothing to revert; the factory weight (16) differs from the
      // engine-default 0 the gallery profile starts from, so restore is available.
      await expect(revert).toBeDisabled();
      await expect(restoreDefault).toBeEnabled();

      await exactWeight.fill("12");
      await exactWeight.press("Enter");
      await page.getByRole("button", { name: "저장", exact: true }).click();
      await expect(page.locator(".profile-message")).toContainText("저장했습니다");
      await expect(revert).toBeDisabled();
      await expect(restoreDefault).toBeEnabled();

      await exactWeight.fill("30");
      await exactWeight.press("Enter");
      await expect(revert).toBeEnabled();
      await revert.click();
      await expect(exactWeight).toHaveValue("12");
      await expect(revert).toBeDisabled();

      await restoreDefault.click();
      await expect(exactWeight).toHaveValue("16");
      await expect(restoreDefault).toBeDisabled();
      await page.getByRole("button", { name: "되돌리기", exact: true }).click();
      await expect(exactWeight).toHaveValue("12");

      const gammaRow = page.locator(".setting-row").filter({ hasText: "감마 방식" });
      const gammaSelect = gammaRow.locator("select");
      await expect(gammaSelect).toHaveValue("-1");
      await gammaSelect.selectOption("2");
      await page.getByRole("button", { name: "기본값 초기화", exact: true }).click();
      await expect(exactWeight).toHaveValue("16");
      await expect(gammaSelect).toHaveValue("0");
      await page.getByRole("button", { name: "되돌리기", exact: true }).click();
      await expect(exactWeight).toHaveValue("12");
      await expect(gammaSelect).toHaveValue("2");

      await page.getByRole("button", { name: "변경 취소", exact: true }).click();
      await expect(exactWeight).toHaveValue("12");
      await expect(gammaSelect).toHaveValue("-1");
    });
  }
});

test.describe("shared a rejected profile mutation requires an explicit snapshot recovery before save or apply", () => {
  test.describe.configure({ mode: "parallel" });
  for (const skin of gallerySkins) {
    test(`a rejected profile mutation requires an explicit snapshot recovery before save or apply ${skin}`, async ({ page }) => {
      await page.goto(`/?view=profiles&gallery=1&lang=en&profile-fail-setting=normal_weight&skin=${skin}`, { waitUntil: "networkidle" });
      await page.getByRole("button", { name: "Glyph shape", exact: true }).click();

      const normalWeight = page.locator(".setting-row").filter({ hasText: "Normal weight" }).locator('input[type="number"]');
      const boldWeight = page.locator(".setting-row").filter({ hasText: "Bold weight" }).locator('input[type="number"]');
      const save = page.getByRole("button", { name: "Save", exact: true });
      const saveAs = page.getByRole("button", { name: "Save as", exact: true });
      const apply = page.getByRole("toolbar", { name: "Profile editing actions" }).getByRole("button", { name: "Apply", exact: true });

      await normalWeight.fill("12");
      await normalWeight.press("Tab");
      await expect(page.getByText("Gallery profile mutation failed.", { exact: true })).toBeVisible();
      await page.getByTestId("preview-invert").click();
      await expect(page.locator(".preview-canvas")).toHaveAttribute("data-dark", "true");
      await expect(page.getByText("Gallery profile mutation failed.", { exact: true })).toBeVisible();
      await expect(save).toBeDisabled();
      await expect(saveAs).toBeDisabled();
      await expect(apply).toBeDisabled();

      await boldWeight.fill("8");
      await boldWeight.press("Tab");
      await expect(save).toBeDisabled();
      await expect(saveAs).toBeDisabled();
      await expect(apply).toBeDisabled();

      await page.getByRole("button", { name: "Discard changes", exact: true }).click();
      await expect(normalWeight).toHaveValue("0");
      await expect(boldWeight).toHaveValue("0");
      await expect(saveAs).toBeEnabled();
      await expect(apply).toBeDisabled();
    });
  }
});

test.describe("shared an unmounted profile preview ignores an in-flight completion", () => {
  test.describe.configure({ mode: "parallel" });
  for (const skin of gallerySkins) {
    test(`an unmounted profile preview ignores an in-flight completion ${skin}`, async ({ page }) => {
      await page.goto(`/?view=profiles&gallery=1&lang=en&ci-smoke=1&preview-delay=1000&skin=${skin}`, { waitUntil: "domcontentloaded" });
      await expect.poll(() => page.evaluate(() => Number(window.sessionStorage.getItem("gallery-preview-started") ?? "0"))).toBeGreaterThan(0);

      await page.locator('[data-nav="overview"]').click();
      await page.waitForTimeout(1200);

      await expect.poll(() => page.evaluate(() => window.sessionStorage.getItem("gallery-preview-crashes") ?? "0")).toBe("0");
      await expect.poll(() => page.evaluate(() => window.sessionStorage.getItem("gallery-profile-ready") ?? "0")).toBe("0");
    });
  }
});

test("guided Apply saves and applies in one click, then hands over to starting the service", async ({ page }) => {
  await page.goto("/?view=profiles&gallery=1&lang=ko&service-runtime=stopped", { waitUntil: "networkidle" });
  await page.getByRole("button", { name: "단계별 설정", exact: true }).click();
  await page.locator(".settings-index").getByRole("button", { name: "실행 프로필 지정", exact: true }).click();
  const card = page.locator(".guided-apply-card");
  const apply = card.getByRole("button", { name: "적용", exact: true });
  const startNow = card.getByRole("button", { name: "지금 서비스 시작", exact: true });
  const appliedNextStart = "저장한 설정을 실행 프로필에 반영했습니다. 서비스를 시작하면 이 설정으로 실행됩니다.";
  await expect(card.getByRole("button")).toHaveText(["프리뷰", "프로필 저장", "다른 이름으로 저장", "적용"]);
  await expect(apply).toBeDisabled();
  await card.getByRole("button", { name: "다른 이름으로 저장", exact: true }).click();
  const dialog = page.getByRole("dialog", { name: "다른 이름으로 저장", exact: true });
  await dialog.getByRole("textbox", { name: "새 프로필 이름" }).fill("Guided copy");
  await dialog.getByRole("button", { name: "저장", exact: true }).click();
  await expect(dialog).toHaveCount(0);
  await expect(apply).toBeEnabled();
  await apply.click();
  await expect(page.locator(".profile-message")).toContainText("실행 프로필로 지정했습니다");
  await expect(startNow).toBeEnabled();
  await expect(apply).toHaveCount(0);

  // An unsaved edit retires the start offer, and one Apply click saves it and
  // publishes it for the next start.
  await page.locator(".settings-index").getByRole("button", { name: "기본 렌더링", exact: true }).click();
  const choice = page.locator('.guided-choice input:not(:checked)').first();
  await choice.check();
  await page.locator(".settings-index").getByRole("button", { name: "실행 프로필 지정", exact: true }).click();
  await expect(startNow).toHaveCount(0);
  await expect(apply).toBeEnabled();
  await apply.click();
  await expect(page.locator(".profile-message")).toHaveText(appliedNextStart);
  await expect(card.getByRole("button", { name: "프로필 저장", exact: true })).toBeDisabled();
  await expect(startNow).toBeEnabled();

  // Saving first still leaves Apply owing the service the saved bytes.
  await page.locator(".settings-index").getByRole("button", { name: "기본 렌더링", exact: true }).click();
  await page.locator('.guided-choice input:not(:checked)').first().check();
  await page.locator(".settings-index").getByRole("button", { name: "실행 프로필 지정", exact: true }).click();
  await card.getByRole("button", { name: "프로필 저장", exact: true }).click();
  await expect(apply).toBeEnabled();
  await apply.click();
  await expect(page.locator(".profile-message")).toHaveText(appliedNextStart);
  await expect(startNow).toBeEnabled();
});
