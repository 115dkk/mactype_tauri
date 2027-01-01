import fs from "node:fs";
import path from "node:path";
import { gallerySkins } from "./windows";
import { expect } from "@playwright/test";

export const galleryRoot = path.resolve(__dirname, "../../artifacts/frontend-gallery");
/* The docked preview is a property of the shipped window size, so the gallery
   reads that size rather than restating it. */
export const defaultWindow = JSON.parse(
  fs.readFileSync(path.resolve(__dirname, "../../control-center/src-tauri/tauri.conf.json"), "utf8"),
).app.windows[0] as { width: number; height: number; minWidth: number; minHeight: number };

export async function overflowingElements(page: import("@playwright/test").Page) {
  return page.evaluate(() => {
    const viewportWidth = document.documentElement.clientWidth;
    const isClippedByAncestor = (element: HTMLElement) => {
      let parent = element.parentElement;
      while (parent && parent !== document.body) {
        const overflowX = window.getComputedStyle(parent).overflowX;
        if (["auto", "scroll", "hidden", "clip"].includes(overflowX)) return true;
        parent = parent.parentElement;
      }
      return false;
    };
    return [...document.querySelectorAll<HTMLElement>("body *")]
      .map((element) => ({ element, rect: element.getBoundingClientRect() }))
      .filter(({ element, rect }) => (rect.right > viewportWidth + 1 || rect.left < -1) && !isClippedByAncestor(element))
      .map(({ element, rect }) => `${element.tagName.toLowerCase()}.${element.className || "-"} [${Math.round(rect.left)}, ${Math.round(rect.right)}]`)
      .slice(0, 12);
  });
}

export async function openServiceDetails(page: import("@playwright/test").Page) {
  const rows = page.locator("details.service-row");
  for (let index = 0; index < await rows.count(); index += 1) {
    const row = rows.nth(index);
    if (!await row.evaluate((element) => (element as HTMLDetailsElement).open)) {
      await row.locator("summary").click();
    }
  }
}

export async function openSharedServiceRow(page: import("@playwright/test").Page, kind: "manual" | "registered") {
  const row = page.locator(`[data-kind="${kind}"]`);
  const summary = row.locator("summary");
  if (await summary.count()) {
    if (!await row.evaluate((element) => (element as HTMLDetailsElement).open)) await summary.click();
  } else if (await row.evaluate((element) => element.tagName === "BUTTON")) {
    await row.click();
  } else {
    await row.getByRole("button").click();
  }
  return page.locator("main");
}

export async function openLegacyControls(page: import("@playwright/test").Page, skin: typeof gallerySkins[number]) {
  if (skin === "classic") await openServiceDetails(page);
  else if (skin === "console") await page.locator(".console-details > summary").click();
  else if (skin === "cupertino") await page.locator('button[data-kind="system"]').click();
  return page.locator('[data-service-backend="legacy-mactray"]');
}

export function profileChoice(page: import("@playwright/test").Page, name: string) {
  return page.locator("[data-applied][data-selected]").filter({ hasText: name });
}

export async function selectProfileChoice(page: import("@playwright/test").Page, name: string) {
  const choice = profileChoice(page, name);
  const radio = choice.getByRole("radio");
  if (await radio.count()) await radio.check();
  else if (await choice.getAttribute("role") === "row") await choice.click();
  else await choice.getByRole("button").first().click();
  await expect(choice).toHaveAttribute("data-selected", "true");
  return choice;
}
