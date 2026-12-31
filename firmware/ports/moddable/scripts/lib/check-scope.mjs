export function scope(paths, full = false) {
  const selected = new Set()
  for (const path of paths) {
    if (
      /^(?:README(?:_ja)?\.md|CODE_OF_CONDUCT(?:_ja)?\.md|CONTRIBUTING\.md|GUIDELINE(?:_ja)?\.md|AGENTS\.md|LICENSE)$/.test(
        path,
      ) ||
      (/^docs\/.*\.md$/.test(path) && !/^docs\/(?:specs\/|operations\/visual-programming-)/.test(path))
    )
      continue
    if (/\.kicad_(pcb|sch)$/.test(path)) selected.add('schematics')
    if (/^case\/|^\.github\/workflows\/solidcraft\.yml$/.test(path)) {
      if (/^case\/solidcraft\/|^\.github\//.test(path)) selected.add('cases')
    } else if (/^schematics\/|^\.github\/workflows\/(build-)?schematics\.yml$/.test(path)) {
      selected.add('schematics')
    } else if (path.startsWith('web/')) selected.add('web')
    else if (/^firmware\/ports\/esp_idf\//.test(path) && !/partition|\.ld$|\/sdk\//.test(path)) selected.add('cpp')
    else if (
      path.startsWith('firmware/ports/moddable/') &&
      !/partition|\.ld$|\/avatar-dsl\/|\/avatar-native\/|\/sdk\//.test(path)
    )
      selected.add('moddable')
    else full = true
  }
  return {
    cpp: full || selected.has('cpp'),
    moddable: full || selected.has('moddable'),
    web: full || selected.has('web'),
    cases: selected.has('cases'),
    schematics: selected.has('schematics'),
  }
}
