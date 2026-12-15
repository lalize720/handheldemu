// Renders docs/store/*.svg to the PNG sizes Google Play asks for (needs Playwright).
const path = require('path');
const { chromium } = require('playwright');
const dir = path.resolve(__dirname, '../../docs/store');
(async () => {
  const browser = await chromium.launch();
  const page = await browser.newPage({ deviceScaleFactor: 1 });
  for (const [name, w, h] of [['icon', 512, 512], ['feature-graphic', 1024, 500]]) {
    await page.setViewportSize({ width: w, height: h });
    await page.goto('file://' + path.join(dir, name + '.svg'));
    await page.screenshot({ path: path.join(dir, name + (name === 'icon' ? '-512' : '') + '.png') });
  }
  await browser.close();
})();
