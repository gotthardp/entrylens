import { readFileSync } from 'node:fs'
import { defineConfig } from 'vitepress'

// The same anchors as on GitHub, so that a link to a section works in both places.
const slugify = (heading: string) =>
  heading
    .trim()
    .toLowerCase()
    .replace(/[^\p{L}\p{N}\s_-]/gu, '')
    .replace(/\s/g, '-')

// The chapters of a document with their sections, read from its headings.
const chapters = (file: string, page: string) => {
  const items: { text: string; link: string; collapsed?: boolean; items?: object[] }[] = []
  const markdown = readFileSync(new URL(`../${file}`, import.meta.url), 'utf8')
  for (const [, level, text] of markdown.matchAll(/^(###?) (.+)$/gm)) {
    const item = { text, link: `${page}#${slugify(text)}` }
    if (level === '##') {
      items.push(item)
    } else {
      const chapter = items[items.length - 1]
      chapter.collapsed = true
      chapter.items = [...(chapter.items ?? []), item]
    }
  }
  return items
}

export default defineConfig({
  title: 'Entrylens',
  description: 'A build-it-yourself people counter for museums and exhibitions',
  lang: 'en',
  cleanUrls: true,

  // html: false shows placeholders such as <version> as text.
  markdown: { html: false, anchor: { slugify } },

  themeConfig: {
    nav: [
      { text: 'User guide', link: '/user-guide' },
      { text: 'Installation', link: '/installation' },
    ],
    sidebar: {
      '/user-guide': chapters('user-guide.md', '/user-guide'),
      '/installation': chapters('installation.md', '/installation'),
    },
    // The left panel lists the sections; phones still get them under "On this page".
    aside: false,
    outline: [2, 3],
    search: { provider: 'local' },
    socialLinks: [{ icon: 'github', link: 'https://github.com/gotthardp/entrylens' }],
  },
})
