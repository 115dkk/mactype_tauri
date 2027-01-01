import { expect, test } from "@playwright/test";
import path from "node:path";
import { galleryLocales, gallerySkins, galleryViews } from "./windows";
import { galleryRoot, overflowingElements } from "./fixtures";

for (const locale of galleryLocales) {
  test(`pending run profile notice fits in ${locale.id}`, async ({ page }, testInfo) => {
    await page.goto(`/?view=execution&gallery=1&lang=${locale.id}&run-profile-pending=1`, { waitUntil: "networkidle" });
    const notice = page.locator("[data-run-profile-pending]");
    await expect(notice).toBeInViewport({ ratio: 1 });
    await expect(notice.getByRole("button")).toBeInViewport({ ratio: 1 });
    expect(await overflowingElements(page)).toEqual([]);
    expect(await notice.evaluate((element) => element.scrollWidth > element.clientWidth)).toBe(false);
    await page.screenshot({
      path: path.join(galleryRoot, `${testInfo.project.name}-execution-state-run-profile-pending-${locale.id}.png`),
      fullPage: true,
    });
  });
}

for (const theme of ["light", "dark"] as const) {
  test(`pending run profile text meets contrast requirements in ${theme}`, async ({ page }, testInfo) => {
    await page.goto(`/?view=execution&gallery=1&lang=en&run-profile-pending=1&theme=${theme}`, { waitUntil: "networkidle" });
    const notice = page.locator("[data-run-profile-pending]");
    await expect(notice).toBeVisible();
    const contrast = await notice.evaluate((element) => {
      const canvas = document.createElement("canvas");
      canvas.width = canvas.height = 1;
      const context = canvas.getContext("2d")!;
      const rgb = (color: string) => {
        context.clearRect(0, 0, 1, 1);
        context.fillStyle = color;
        context.fillRect(0, 0, 1, 1);
        return Array.from(context.getImageData(0, 0, 1, 1).data).slice(0, 3);
      };
      const luminance = (color: number[]) => color.map((channel) => {
        const value = channel / 255;
        return value <= 0.04045 ? value / 12.92 : ((value + 0.055) / 1.055) ** 2.4;
      }).reduce((sum, value, index) => sum + value * [0.2126, 0.7152, 0.0722][index], 0);
      const background = rgb(getComputedStyle(element).backgroundColor);
      const title = rgb(getComputedStyle(element.querySelector("strong")!).color);
      const paragraph = rgb(getComputedStyle(element.querySelector("p")!).color);
      const ratio = (color: number[]) => (Math.max(luminance(color), luminance(background)) + 0.05)
        / (Math.min(luminance(color), luminance(background)) + 0.05);
      return { background, title, paragraph, titleRatio: ratio(title), paragraphRatio: ratio(paragraph) };
    });
    expect(contrast.titleRatio).toBeGreaterThanOrEqual(4.5);
    expect(contrast.paragraphRatio).toBeGreaterThanOrEqual(4.5);
    console.log(`Run profile notice contrast (${testInfo.project.name}, ${theme}): ${JSON.stringify(contrast)}`);
    await page.screenshot({
      path: path.join(galleryRoot, `${testInfo.project.name}-execution-state-run-profile-pending-${theme}-en.png`),
      fullPage: true,
    });
  });
}

for (const wording of [
  { locale: "ko", expected: "Control Center 서비스", forbidden: "신식 서비스" },
  { locale: "zh-CN", expected: "Control Center 服务", forbidden: "新式服务" },
  { locale: "zh-TW", expected: "Control Center 服務", forbidden: "新式服務" },
] as const) {
  test(`service terminology is natural in ${wording.locale}`, async ({ page }) => {
    await page.goto(`/?view=execution&gallery=1&lang=${wording.locale}&system-service=ready`, { waitUntil: "networkidle" });
    const main = page.locator("main");
    await expect(main).toContainText(wording.expected);
    await expect(main).not.toContainText(wording.forbidden);
  });
}

for (const view of galleryViews) {
  for (const locale of galleryLocales) {
    test(`${view.id} renders fully in ${locale.id}`, async ({ page }, testInfo) => {
      const failures: string[] = [];
      page.on("console", (message) => {
        if (message.type() === "error") failures.push(`console: ${message.text()}`);
      });
      page.on("pageerror", (error) => failures.push(`pageerror: ${error.message}`));
      page.on("crash", () => failures.push("renderer process crashed"));

      await page.goto(`/?view=${view.id}&gallery=1&lang=${locale.id}`, { waitUntil: "networkidle" });
      await expect(page.locator("html")).toHaveAttribute("lang", locale.id);
      await expect(page.locator("html")).toHaveAttribute("dir", locale.direction);
      await expect(page.locator("body")).toHaveAttribute("data-rendered", "true");
      await expect(page.locator("body")).toHaveAttribute("data-view", view.id);
      await expect(page.locator("body")).toHaveAttribute("data-locale", locale.id);
      await expect(page.getByRole("heading", { level: 1, name: view.title[locale.id] })).toBeVisible();
      expect(await page.locator("main").innerText()).toMatch(locale.script);
      expect(await overflowingElements(page), `${locale.id} view must not overflow horizontally`).toEqual([]);
      expect(failures, failures.join("\n")).toEqual([]);

      await page.screenshot({
        path: path.join(galleryRoot, `${testInfo.project.name}-${view.id}-${locale.id}.png`),
        fullPage: true,
      });
    });
  }
}

for (const skin of gallerySkins) {
  test(`the window never scrolls as a document in ${skin}`, async ({ page }, testInfo) => {
    test.skip(testInfo.project.name === "mobile-390", "Narrow windows scroll the document by design");
    const measure = () => page.evaluate(() => ({
      document: document.documentElement.scrollHeight - document.documentElement.clientHeight,
      body: document.body.scrollHeight - document.body.clientHeight,
    }));
    for (const view of galleryViews) {
      await page.goto(`/?view=${view.id}&gallery=1&lang=ko&skin=${skin}`, { waitUntil: "networkidle" });
      await expect(page.locator("html")).toHaveAttribute("data-skin", skin);
      expect(await measure(), `${skin} ${view.id} must keep the window unscrollable`).toEqual({ document: 0, body: 0 });
    }

    /* At 1000x700 the diagnostics search label sits below the fold. Its
       screen-reader-only span is absolutely positioned; before the scroll
       containers were positioned it escaped the work area and gave the
       document 24 px of scroll. */
    await page.setViewportSize({ width: 1000, height: 700 });
    await page.goto(`/?view=diagnostics&gallery=1&lang=ko&skin=${skin}`, { waitUntil: "networkidle" });
    expect(await measure(), `${skin} diagnostics at 1000x700 must keep the window unscrollable`).toEqual({ document: 0, body: 0 });
    const search = page.locator(".event-search").first();
    if (await search.count()) {
      await search.scrollIntoViewIfNeeded();
      await expect(search).toBeInViewport();
      expect(await measure(), `${skin} diagnostics must reach its search field without moving the window`).toEqual({ document: 0, body: 0 });
    }
  });
}

test("language setting switches every supported locale and persists", async ({ page }, testInfo) => {
  await page.goto("/?view=overview&gallery=1&lang=ko", { waitUntil: "networkidle" });
  for (const locale of galleryLocales) {
    await page.getByTestId("language-picker-trigger").click();
    await page.locator(`[data-locale-option="${locale.id}"]`).click();
    await expect(page.locator("html")).toHaveAttribute("lang", locale.id);
    await expect(page.locator("html")).toHaveAttribute("dir", locale.direction);
    await expect(page.getByRole("heading", { level: 1, name: galleryViews[0].title[locale.id] })).toBeVisible();
  }

  await page.getByTestId("language-picker-trigger").click();
  await page.locator('[data-locale-option="en"]').click();
  await expect(page.getByRole("button", { name: "Dark theme" })).toBeVisible();

  await page.goto("/?view=overview&gallery=1", { waitUntil: "networkidle" });
  await expect(page.getByTestId("language-picker-trigger")).toHaveText("English");
  await expect(page.getByRole("heading", { level: 1, name: "Overview" })).toBeVisible();
  await page.screenshot({ path: path.join(galleryRoot, `${testInfo.project.name}-language-en.png`), fullPage: true });
});

test("sidebar preferences stay at the bottom and yield to scrolling when height is tight", async ({ page }, testInfo) => {
  test.skip(testInfo.project.name !== "desktop-1280", "Desktop sidebar behavior is width-specific");
  await page.setViewportSize({ width: 1280, height: 800 });
  await page.goto("/?view=overview&gallery=1&lang=ko", { waitUntil: "networkidle" });
  const sidebar = page.locator(".navigation");
  const preferences = page.locator(".navigation-preferences");

  const roomyGap = await page.evaluate(() => {
    const sidebarRect = document.querySelector<HTMLElement>(".navigation")!.getBoundingClientRect();
    const preferencesRect = document.querySelector<HTMLElement>(".navigation-preferences")!.getBoundingClientRect();
    return sidebarRect.bottom - preferencesRect.bottom;
  });
  expect(roomyGap).toBeCloseTo(16, 0);
  await page.screenshot({ path: path.join(galleryRoot, "desktop-sidebar-preferences-roomy.png"), fullPage: true });

  await page.setViewportSize({ width: 1280, height: 300 });
  const tightMetrics = await sidebar.evaluate((element) => {
    element.scrollTop = 0;
    const preferencesRect = element.querySelector<HTMLElement>(".navigation-preferences")!.getBoundingClientRect();
    return {
      overflows: element.scrollHeight > element.clientHeight,
      preferencesBelowFold: preferencesRect.bottom > element.getBoundingClientRect().bottom,
    };
  });
  expect(tightMetrics).toEqual({ overflows: true, preferencesBelowFold: true });

  await sidebar.evaluate((element) => element.scrollTo({ top: element.scrollHeight }));
  await expect.poll(async () => {
    const sidebarBox = await sidebar.boundingBox();
    const preferencesBox = await preferences.boundingBox();
    return Math.round((sidebarBox?.y ?? 0) + (sidebarBox?.height ?? 0) - ((preferencesBox?.y ?? 0) + (preferencesBox?.height ?? 0)));
  }).toBe(16);
  await page.screenshot({ path: path.join(galleryRoot, "desktop-sidebar-preferences-tight.png") });
  await page.getByRole("button", { name: "어두운 테마" }).click();
  await expect(page.locator("html")).toHaveAttribute("data-theme", "dark");
  await page.getByTestId("language-picker-trigger").click();
  await page.locator('[data-locale-option="en"]').click();
  await expect(page.getByRole("heading", { level: 1, name: "Overview" })).toBeVisible();
});

test("dark language menu and custom titlebar follow the application theme", async ({ page }, testInfo) => {
  await page.goto("/?view=overview&gallery=1&lang=ko", { waitUntil: "networkidle" });
  await expect(page.getByRole("button", { name: "창 최소화" })).toBeVisible();
  await expect(page.getByRole("button", { name: "창 최대화 또는 복원" })).toBeVisible();
  await expect(page.getByRole("button", { name: "창 닫기" })).toBeVisible();

  await page.getByRole("button", { name: "어두운 테마" }).click();
  await page.getByTestId("language-picker-trigger").click();
  const menu = page.getByRole("listbox", { name: "표시 언어" });
  await expect(menu).toBeVisible();
  const themeColors = await page.evaluate(() => ({
    menu: getComputedStyle(document.querySelector<HTMLElement>(".preference-menu")!).backgroundColor,
    titlebar: getComputedStyle(document.querySelector<HTMLElement>(".window-titlebar")!).backgroundColor,
  }));
  expect(themeColors).toEqual({ menu: "rgb(25, 32, 39)", titlebar: "rgb(25, 32, 39)" });
  expect(await menu.evaluate((element) => element.scrollHeight > element.clientHeight)).toBe(true);
  await page.screenshot({ path: path.join(galleryRoot, `${testInfo.project.name}-dark-language-titlebar.png`), fullPage: true });
});

for (const failure of ["access", "read", "write"] as const) {
  test(`preferences remain usable when localStorage ${failure} throws`, async ({ page }) => {
    const failures: string[] = [];
    page.on("pageerror", (error) => failures.push(error.message));
    await page.addInitScript((failure) => {
      Object.defineProperty(navigator, "language", { get: () => "en-US" });
      const unavailable = () => { throw new DOMException("Storage unavailable", "SecurityError"); };
      if (failure === "access") {
        Object.defineProperty(window, "localStorage", { get: unavailable });
      } else {
        Object.defineProperty(Storage.prototype, failure === "read" ? "getItem" : "setItem", { value: unavailable });
      }
    }, failure);

    await page.goto("/?view=overview&gallery=1", { waitUntil: "networkidle" });
    await expect(page.locator("body")).toHaveAttribute("data-rendered", "true");
    await expect(page.locator("html")).toHaveAttribute("lang", "en");
    await expect(page.locator("html")).toHaveAttribute("data-theme", "light");
    await expect(page.getByRole("heading", { level: 1, name: "Overview" })).toBeVisible();

    await page.getByRole("button", { name: "Dark theme" }).click();
    await expect(page.locator("html")).toHaveAttribute("data-theme", "dark");
    await page.getByTestId("language-picker-trigger").click();
    await page.locator('[data-locale-option="ko"]').click();
    await expect(page.locator("html")).toHaveAttribute("lang", "ko");

    await page.goto("/?view=files&gallery=1&fresh=1&lang=fr&theme=dark", { waitUntil: "networkidle" });
    await expect(page.locator("html")).toHaveAttribute("lang", "fr");
    await expect(page.locator("html")).toHaveAttribute("data-theme", "dark");
    await expect(page.locator('.profile-card[data-selected="true"] .profile-card-title strong')).toHaveText("Default");

    await page.goto("/?view=diagnostics&gallery=1&lang=en&theme=dark", { waitUntil: "networkidle" });
    const summaries = page.locator('.event-row[data-code="injection-summary"]');
    const hideSummaries = page.locator('.event-view-option[data-option="hideInjectionSummary"]').getByRole("switch");
    await expect(hideSummaries).not.toBeChecked();
    await expect(summaries).toHaveCount(4);
    await hideSummaries.check();
    await expect(summaries).toHaveCount(0);
    expect(failures).toEqual([]);
  });
}

for (const failure of ["access", "read", "write"] as const) {
  test(`explicit skin survives localStorage ${failure} failure`, async ({ page }) => {
    await page.addInitScript((failure) => {
      const unavailable = () => { throw new DOMException("Storage unavailable", "SecurityError"); };
      if (failure === "access") Object.defineProperty(window, "localStorage", { get: unavailable });
      else Object.defineProperty(Storage.prototype, failure === "read" ? "getItem" : "setItem", { value: unavailable });
    }, failure);
    await page.goto("/?view=overview&gallery=1&lang=en&skin=console", { waitUntil: "networkidle" });
    await expect(page.locator("html")).toHaveAttribute("data-skin", "console");
    await expect(page.locator("body")).toHaveAttribute("data-rendered", "true");
    await expect(page.locator(".app-recovery")).toHaveCount(0);
  });
}

test("preference query overrides persist and invalid values use stored or default choices", async ({ page }) => {
  await page.addInitScript(() => {
    Object.defineProperty(navigator, "language", { get: () => "zh-HK" });
  });
  await page.goto("/?view=overview&gallery=1&lang=fr&theme=dark", { waitUntil: "networkidle" });
  await expect(page.locator("html")).toHaveAttribute("lang", "fr");
  await expect(page.locator("html")).toHaveAttribute("data-theme", "dark");
  expect(await page.evaluate(() => ({
    locale: localStorage.getItem("mactype-control-center.locale"),
    theme: localStorage.getItem("mactype-control-center.theme"),
  }))).toEqual({ locale: "fr", theme: "dark" });

  await page.goto("/?view=overview&gallery=1&lang=invalid&theme=invalid", { waitUntil: "networkidle" });
  await expect(page.locator("html")).toHaveAttribute("lang", "fr");
  await expect(page.locator("html")).toHaveAttribute("data-theme", "dark");

  await page.goto("/?view=overview&gallery=1&lang=de&theme=light", { waitUntil: "networkidle" });
  await expect(page.locator("html")).toHaveAttribute("lang", "de");
  await expect(page.locator("html")).toHaveAttribute("data-theme", "light");
  await page.goto("/?view=overview&gallery=1", { waitUntil: "networkidle" });
  await expect(page.locator("html")).toHaveAttribute("lang", "de");
  await expect(page.locator("html")).toHaveAttribute("data-theme", "light");

  await page.evaluate(() => {
    localStorage.setItem("mactype-control-center.locale", "invalid");
    localStorage.setItem("mactype-control-center.theme", "invalid");
    localStorage.setItem("mactype-control-center.event-view", "{invalid");
  });
  await page.goto("/?view=diagnostics&gallery=1&lang=invalid&theme=invalid", { waitUntil: "networkidle" });
  await expect(page.locator("html")).toHaveAttribute("lang", "zh-TW");
  await expect(page.locator("html")).toHaveAttribute("data-theme", "light");
  await expect(page.locator('.event-view-option input:checked')).toHaveCount(0);
  await expect(page.locator('.event-row[data-code="injection-summary"]')).toHaveCount(4);
});

test("theme setting persists across launches", async ({ page }) => {
  await page.goto("/?view=overview&gallery=1&lang=ko", { waitUntil: "networkidle" });
  await page.getByRole("button", { name: "어두운 테마" }).click();
  await expect(page.locator("html")).toHaveAttribute("data-theme", "dark");

  await page.reload({ waitUntil: "networkidle" });
  await expect(page.locator("html")).toHaveAttribute("data-theme", "dark");
  await expect(page.getByRole("button", { name: "밝은 테마" })).toBeVisible();

  await page.getByRole("button", { name: "밝은 테마" }).click();
  await page.reload({ waitUntil: "networkidle" });
  await expect(page.locator("html")).toHaveAttribute("data-theme", "light");
  await expect(page.getByRole("button", { name: "어두운 테마" })).toBeVisible();
});

for (const skin of gallerySkins) {
  for (const theme of ["light", "dark"] as const) {
    test(`skin ${skin} renders every view in the ${theme} theme`, async ({ page }, testInfo) => {
      for (const view of galleryViews) {
        await page.goto(`/?view=${view.id}&gallery=1&lang=ko&skin=${skin}&theme=${theme}`, { waitUntil: "networkidle" });
        await expect(page.locator("html")).toHaveAttribute("data-skin", skin);
        await expect(page.locator("html")).toHaveAttribute("data-theme", theme);
        await expect(page.getByRole("heading", { level: 1, name: view.title.ko })).toBeVisible();
        await expect(page.getByTestId("skin-picker-trigger")).toBeVisible();
        await expect(page.getByTestId("language-picker-trigger")).toBeVisible();
        expect(await overflowingElements(page), `${skin}/${theme}/${view.id} must not overflow horizontally`).toEqual([]);
        await page.screenshot({
          path: path.join(galleryRoot, `${testInfo.project.name}-skin-${skin}-${theme}-${view.id}-ko.png`),
          fullPage: true,
        });
      }
    });
  }
}

test("the skin picker switches skins and the choice survives a reload", async ({ page }) => {
  await page.goto("/?view=overview&gallery=1&lang=ko", { waitUntil: "networkidle" });
  await expect(page.locator("html")).toHaveAttribute("data-skin", "classic");
  await page.getByTestId("skin-picker-trigger").click();
  await page.locator("[data-skin-option=\"cupertino\"]").click();
  await expect(page.locator("html")).toHaveAttribute("data-skin", "cupertino");
  await expect(page.getByTestId("skin-picker-trigger")).toHaveText("Cupertino");
  await page.reload({ waitUntil: "networkidle" });
  await expect(page.locator("html")).toHaveAttribute("data-skin", "cupertino");
  await page.getByTestId("skin-picker-trigger").click();
  await page.locator("[data-skin-option=\"classic\"]").click();
  await expect(page.locator("html")).toHaveAttribute("data-skin", "classic");
});

/* Each skin arranges the same pages in its own paradigm; these prove the
   paradigm-specific interactions rather than the shared page logic. */
test("the Cupertino sidebar search filters the navigation", async ({ page }, testInfo) => {
  /* The phone layout folds the sidebar into a rail without the search field. */
  test.skip(testInfo.project.name === "mobile-390", "the sidebar search exists only in the pane layout");
  await page.goto("/?view=overview&gallery=1&lang=ko&skin=cupertino", { waitUntil: "networkidle" });
  await expect(page.locator(".cupertino-side-items .cupertino-item")).toHaveCount(6);
  await page.locator(".cupertino-side .cupertino-search input").fill("진단");
  await expect(page.locator(".cupertino-side-items .cupertino-item")).toHaveCount(1);
  await page.locator(".cupertino-side .cupertino-search input").fill("없는 항목");
  await expect(page.locator(".cupertino-side-empty")).toBeVisible();
});
