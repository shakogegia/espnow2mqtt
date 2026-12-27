/**
 * GitHub colors a ```diff block, but its plus and minus signs would end up in a copied config.
 * VitePress has its own way to mark lines, and its copy button leaves out the removed ones.
 *
 * The block is YAML, unless it names another language, such as ```diff cpp [Arduino].
 */
export function markDiff(info: string, content: string): { info: string; content: string } | undefined {
  const [, language = 'yaml', title = ''] = /^diff(?: (\w+))?( \[.+\])?$/.exec(info.trim()) ?? []
  if (!/^diff\b/.test(info)) return
  const comment = language === 'yaml' ? '#' : '//'
  return {
    info: language + title,
    content: content
      .replace(/^-\n/gm, '')
      .replace(/^([-+ ]?)(.*)$/gm, (_, sign, line) =>
        line && sign.trim() ? `${line} ${comment} [!code ${sign}${sign}]` : line,
      ),
  }
}

/** Turn the blocks between two comments into tabs. GitHub has no tabs, so it shows them below each other. */
export const withTabs = (source: string) =>
  source.replace(/^<!-- tabs -->$/gm, '::: code-group').replace(/^<!-- \/tabs -->$/gm, ':::')
