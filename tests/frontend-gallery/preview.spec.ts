import { expect, test } from "@playwright/test";
import path from "node:path";
import { gallerySkins } from "./windows";
import { galleryRoot, defaultWindow, overflowingElements } from "./fixtures";

test.describe("shared profile preview docks as a full-height right column at wide widths", () => {
  test.describe.configure({ mode: "parallel" });
  for (const skin of gallerySkins) {
    test(`profile preview docks as a full-height right column at wide widths ${skin}`, async ({ page }, testInfo) => {
      test.skip(testInfo.project.name !== "desktop-1280", "Docked preview behavior is width-specific");
      await page.setViewportSize({ width: 1680, height: 900 });
      await page.goto(`/?view=profiles&gallery=1&lang=ko&skin=${skin}`, { waitUntil: "networkidle" });

      await expect(page.locator('.settings-workspace[data-preview-docked="true"]')).toHaveCount(1);
      await expect(page.locator(".preview-resizer")).toHaveCount(0);
      const formBox = await page.locator(".settings-form").boundingBox();
      const previewBox = await page.locator(".preview-panel").boundingBox();
      expect(formBox).not.toBeNull();
      expect(previewBox).not.toBeNull();
      expect(previewBox!.x, "docked preview must sit right of the settings form").toBeGreaterThanOrEqual(formBox!.x + formBox!.width);
      expect(await overflowingElements(page)).toEqual([]);
      await page.screenshot({ path: path.join(galleryRoot, `${testInfo.project.name}-${skin}-preview-docked-ko.png`), fullPage: true });
    });
  }
});

test.describe("shared the shipped default window docks the preview and never resamples the sample", () => {
  test.describe.configure({ mode: "parallel" });
  for (const skin of gallerySkins) {
    test(`the shipped default window docks the preview and never resamples the sample ${skin}`, async ({ page }, testInfo) => {
      test.skip(testInfo.project.name !== "desktop-1280", "The default window is a single size");
      await page.setViewportSize(defaultWindow);
      await page.goto(`/?view=profiles&gallery=1&lang=ko&skin=${skin}`, { waitUntil: "networkidle" });

      await expect(page.locator('.settings-workspace[data-preview-docked="true"]')).toHaveCount(1);

      // A strip is a bitmap drawn at the width the panel asked for. Asking for more
      // than the canvas holds makes the browser scale it down, which shrinks the
      // glyphs below the size the reader picked and defeats the preview.
      const strip = page.locator(".preview-strip img").first();
      for (const size of ["12", "14", "18"]) {
        await page.getByRole("combobox", { name: "프리뷰 크기" }).selectOption(size);
        await expect(strip).toHaveJSProperty("complete", true);
        const scale = await strip.evaluate((image) => {
          const rendered = image.getBoundingClientRect().width;
          return rendered / Number((image as HTMLImageElement).getAttribute("width"));
        });
        expect(scale, `the ${size} pt sample must render at its own size in the docked column`).toBeCloseTo(1, 2);
      }

      expect(await overflowingElements(page)).toEqual([]);
      await page.screenshot({ path: path.join(galleryRoot, `${testInfo.project.name}-${skin}-preview-default-window-ko.png`), fullPage: true });
    });
  }
});

test("native preview display mode dropdown drives the runtime adapter", async ({ page }, testInfo) => {
  test.skip(testInfo.project.name !== "desktop-1280", "The preview footer is hidden on compact layouts");
  await page.goto("/?view=profiles&gallery=1&lang=ko", { waitUntil: "networkidle" });

  const modeSelect = page.getByRole("combobox", { name: "표시 방식" });
  await expect(modeSelect).toBeVisible();
  await expect(modeSelect.locator("option")).toHaveText(["견본", "크기 사다리", "윈도우", "나열 표시"]);

  const nativePreviewState = () => page.evaluate(() => window.sessionStorage.getItem("gallery-native-preview"));
  const nativePreviewBackground = () => page.evaluate(() => window.sessionStorage.getItem("gallery-native-preview-background"));
  await page.getByRole("button", { name: "실시간 미리보기 창 열기" }).click();
  await expect.poll(nativePreviewState).toBe("sample");
  await expect.poll(nativePreviewBackground).toBe("#EEF1F4");
  /* The window draws its own chrome from the strings the Control Center hands over. */
  type NativeOptions = { labels?: Record<string, string>; sizes?: number[]; fontFace?: string; theme?: string; inverted?: boolean; chrome?: { skin?: string } };
  const nativeOptions = () => page.evaluate(() => JSON.parse(window.sessionStorage.getItem("gallery-native-preview-options") ?? "{}") as NativeOptions);
  const options = await nativeOptions();
  expect(options.labels?.title).toBe("MacType 실제 미리보기");
  expect(options.labels?.invert).toBe("색 반전");
  expect(options.sizes?.length).toBeGreaterThan(5);
  expect(options.theme).toBe("light");
  expect(options.inverted).toBe(false);
  expect(options.chrome?.skin).toBe("classic");
  await modeSelect.selectOption("ladder");
  await expect.poll(nativePreviewState).toBe("ladder");
  // The invert choice reaches the open window as a flag over the theme's base
  // colours (the window swaps them itself), and it survives a display-mode change.
  await page.getByRole("button", { name: "색 반전" }).click();
  await expect.poll(async () => (await nativeOptions()).inverted).toBe(true);
  await expect.poll(nativePreviewBackground).toBe("#EEF1F4");
  await modeSelect.selectOption("listing");
  await expect.poll(nativePreviewState).toBe("listing");
  await expect.poll(async () => (await nativeOptions()).inverted).toBe(true);
  await page.getByRole("button", { name: "색 반전" }).click();
  await expect.poll(async () => (await nativeOptions()).inverted).toBe(false);
  await expect.poll(nativePreviewBackground).toBe("#EEF1F4");
  // The window hiding itself (Escape, close button) flips the toggle without a click.
  await expect(page.getByRole("button", { name: "실시간 미리보기 창 닫기" })).toBeVisible();
  await page.evaluate(() => window.dispatchEvent(new CustomEvent("gallery-native-preview-state", { detail: { visible: false, displayMode: "listing", background: "#EEF1F4" } })));
  await expect(page.getByRole("button", { name: "실시간 미리보기 창 열기" })).toBeVisible();
  await expect.poll(nativePreviewState).toBe("hidden");
  await page.getByRole("button", { name: "실시간 미리보기 창 열기" }).click();
  await expect.poll(nativePreviewState).toBe("listing");
  await page.getByRole("button", { name: "실시간 미리보기 창 닫기" }).click();
  await expect.poll(nativePreviewState).toBe("hidden");
  expect(await overflowingElements(page)).toEqual([]);
});

test.describe("shared preview comparison renders the saved and edited sides only while edits exist", () => {
  test.describe.configure({ mode: "parallel" });
  for (const skin of gallerySkins) {
    test(`preview comparison renders the saved and edited sides only while edits exist ${skin}`, async ({ page }, testInfo) => {
      test.skip(testInfo.project.name !== "desktop-1280", "The preview toolbar wraps on compact layouts");
      await page.goto(`/?view=profiles&gallery=1&lang=ko&skin=${skin}`, { waitUntil: "networkidle" });

      const compare = page.getByRole("button", { name: "비교", exact: true });
      const strips = page.locator(".preview-strip");
      await expect(compare).toBeDisabled();
      const baseline = await strips.count();
      expect(baseline).toBeGreaterThan(0);

      const firstSelect = page.locator(".setting-row select").first();
      const initialOption = await firstSelect.inputValue();
      const nextOption = await firstSelect.locator("option").evaluateAll((options, current) => options.map((option) => (option as HTMLOptionElement).value).find((value) => value !== current), initialOption);
      if (!nextOption) throw new Error("The first profile setting must expose an alternate option");
      await firstSelect.selectOption(nextOption);
      await expect(compare).toBeEnabled();

      await compare.click();
      await expect(compare).toHaveAttribute("aria-pressed", "true");
      await expect(strips).toHaveCount(baseline * 2);
      await expect(page.locator(".preview-strip figcaption").first()).toContainText("저장본");
      await expect(page.locator(".preview-strip figcaption").nth(1)).toContainText("편집본");
      expect(await overflowingElements(page)).toEqual([]);
      await page.screenshot({ path: path.join(galleryRoot, `${testInfo.project.name}-${skin}-preview-compare-ko.png`), fullPage: true });

      // Saving makes both sides identical, so the comparison switches itself off.
      await page.getByRole("button", { name: "저장", exact: true }).click();
      await expect(compare).toBeDisabled();
      await expect(compare).toHaveAttribute("aria-pressed", "false");
      await expect(strips).toHaveCount(baseline);
    });
  }
});

test.describe("shared RGB comparison replaces the completed preview stack atomically", () => {
  test.describe.configure({ mode: "parallel" });
  for (const skin of gallerySkins) {
    test(`RGB comparison replaces the completed preview stack atomically ${skin}`, async ({ page }, testInfo) => {
      test.skip(testInfo.project.name !== "desktop-1280", "The four-channel preview is docked at desktop width");
      await page.goto(`/?view=overview&gallery=1&lang=ko&preview-delay=25&skin=${skin}`, { waitUntil: "networkidle" });
      await page.locator('[data-nav="guided"]').click();
      await page.locator("main").getByRole("button", { name: "LCD 배열과 색조" }).click();

      const strips = page.locator(".preview-strip");
      await expect(strips).toHaveCount(4);
      const firstSlider = page.locator('.setting-row input[type="range"]').first();
      await firstSlider.focus();
      await firstSlider.press("ArrowRight");
      const compare = page.getByRole("button", { name: "비교", exact: true });
      await expect(compare).toBeEnabled();

      await page.locator(".preview-canvas").evaluate((canvas) => {
        const counts = [canvas.querySelectorAll(".preview-strip").length];
        window.sessionStorage.setItem("gallery-preview-strip-counts", counts.join(","));
        const observer = new MutationObserver(() => {
          counts.push(canvas.querySelectorAll(".preview-strip").length);
          window.sessionStorage.setItem("gallery-preview-strip-counts", counts.join(","));
        });
        observer.observe(canvas, { childList: true, subtree: true });
      });

      await compare.click();
      await expect(strips).toHaveCount(8);
      const observedCounts = await page.evaluate(() => (window.sessionStorage.getItem("gallery-preview-strip-counts") ?? "")
        .split(",")
        .filter(Boolean)
        .map(Number));
      expect(observedCounts, "comparison must keep the old four-line stack until all eight replacements are ready")
        .toEqual(expect.arrayContaining([4, 8]));
      expect(observedCounts.filter((count) => count !== 4 && count !== 8)).toEqual([]);
    });
  }
});

test("the preview canvas follows the window theme and the invert control flips it", async ({ page }) => {
  await page.goto("/?view=profiles&gallery=1&lang=ko&theme=dark", { waitUntil: "networkidle" });
  const canvas = page.getByRole("img", { name: "현재 설정의 글자 렌더링 프리뷰" });
  await expect(canvas).toHaveAttribute("data-dark", "true");
  const invert = page.getByTestId("preview-invert");
  await expect(invert).toHaveAttribute("aria-pressed", "false");
  await invert.click();
  await expect(canvas).toHaveAttribute("data-dark", "false");
  await expect(invert).toHaveAttribute("aria-pressed", "true");
  await page.goto("/?view=overview&gallery=1&lang=ko&skin=console&theme=light", { waitUntil: "networkidle" });
  const board = page.locator(".console-specimen-panel .specimen-board");
  await expect(board).toHaveAttribute("data-dark", "false");
  await page.getByRole("button", { name: "색 반전" }).click();
  await expect(board).toHaveAttribute("data-dark", "true");
});
