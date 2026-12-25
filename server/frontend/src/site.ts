// SPDX-License-Identifier: MPL-2.0

/**
 * Name of the site, filled into `index.html` by the server from its configuration; empty if none is
 * set (the server's default is "Entrylens").
 */
export const siteName = (() => {
  const name =
    document
      .querySelector('meta[name="entrylens-title"]')
      ?.getAttribute("content") ?? "";
  return name === "%ENTRYLENS_TITLE%" || name === "Entrylens" ? "" : name;
})();

/** The title of the browser's tab and of the pages: "Entrylens / Site name". */
export const siteTitle = siteName ? `Entrylens / ${siteName}` : "Entrylens";

document.title = siteTitle;
