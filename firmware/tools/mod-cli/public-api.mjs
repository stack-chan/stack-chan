import { existsSync, readdirSync, readFileSync, statSync } from 'node:fs'
import path from 'node:path'
import ts from 'typescript-syntax'

const hostInternal = (name) => name === 'http-server-service' || /^stackchan\/voice(?:\/|$)/.test(name)

export function checkImports(file, text, onRelativeImport = () => {}) {
  const source = ts.createSourceFile(file, text, ts.ScriptTarget.Latest, true)
  const diagnostics = []
  function report(specifier) {
    if (!ts.isStringLiteralLike(specifier)) return
    if (/^\.\.?\//.test(specifier.text)) onRelativeImport(specifier.text)
    if (!hostInternal(specifier.text)) return
    const { line } = source.getLineAndCharacterOfPosition(specifier.getStart())
    diagnostics.push(`${file}:${line + 1}: use context for HTTP and voice; ${specifier.text} is type-only in MODs`)
  }
  function visit(node) {
    if (ts.isImportDeclaration(node)) {
      const clause = node.importClause
      const bindings = clause?.namedBindings
      const typesOnly =
        clause?.isTypeOnly ||
        (!clause?.name &&
          bindings &&
          ts.isNamedImports(bindings) &&
          bindings.elements.length > 0 &&
          bindings.elements.every((item) => item.isTypeOnly))
      if (!typesOnly) report(node.moduleSpecifier)
    } else if (ts.isExportDeclaration(node) && node.moduleSpecifier) {
      const clause = node.exportClause
      const typesOnly =
        node.isTypeOnly ||
        (clause &&
          ts.isNamedExports(clause) &&
          clause.elements.length > 0 &&
          clause.elements.every((item) => item.isTypeOnly))
      if (!typesOnly) report(node.moduleSpecifier)
    } else if (
      ts.isImportEqualsDeclaration(node) &&
      !node.isTypeOnly &&
      ts.isExternalModuleReference(node.moduleReference)
    ) {
      if (node.moduleReference.expression) report(node.moduleReference.expression)
    } else if (
      ts.isCallExpression(node) &&
      (node.expression.kind === ts.SyntaxKind.ImportKeyword ||
        (ts.isIdentifier(node.expression) && node.expression.text === 'require') ||
        (ts.isPropertyAccessExpression(node.expression) && node.expression.name.text === 'importNow'))
    ) {
      if (node.arguments.length > 0) report(node.arguments[0])
    }
    ts.forEachChild(node, visit)
  }
  visit(source)
  return diagnostics
}

const extensions = ['.ts', '.js', '.tsx', '.jsx', '.mts', '.mjs', '.cts', '.cjs']

function isSource(file) {
  return extensions.includes(path.extname(file)) && !/\.d\.[cm]?ts$/.test(file)
}

function platformSection(platforms, target) {
  const entries = Object.entries(platforms ?? {})
  const parts = target.split('/')
  while (parts.length) {
    const name = parts.join('/')
    const match = entries.find(([key]) => {
      if (key.endsWith('/*')) return name.startsWith(key.slice(0, -1))
      if (key.startsWith('*/')) return name.endsWith(key.slice(1))
      return key === name
    })
    if (match) return match[1]
    parts.pop()
  }
  return platforms?.['...']
}

function expandVariables(value, variables, resolving = new Set()) {
  if (typeof value !== 'string') return undefined
  const expanded = value.replace(/\$\(([^)]+)\)/g, (reference, key) => {
    if (resolving.has(key)) return reference
    return expandVariables(variables.get(key), variables, new Set([...resolving, key])) ?? reference
  })
  return expanded.includes('$(') ? undefined : expanded
}

function collectBuild(directory, build, variables) {
  for (const [key, value] of Object.entries(build ?? {})) {
    const name = key.endsWith(' ?=') ? key.slice(0, -3) : key
    if (name !== key && variables.has(name)) continue
    const resolved = expandVariables(value, variables) ?? value
    variables.set(
      name,
      typeof resolved === 'string' && resolved.startsWith('./') ? path.resolve(directory, resolved) : resolved,
    )
  }
}

export function checkProject(input, target, env = process.env) {
  input = path.resolve(input)
  const root = path.dirname(input)
  const scannedSources = new Set()
  const manifests = new Map()

  function checkSource(file) {
    if (scannedSources.has(file) || !isSource(file) || !statSync(file, { throwIfNoEntry: false })?.isFile()) return
    scannedSources.add(file)
    const diagnostics = checkImports(path.relative(root, file), readFileSync(file, 'utf8'), (specifier) => {
      const source = path.resolve(path.dirname(file), specifier)
      if (isSource(source)) {
        if (existsSync(source)) checkSource(source)
        else if (source.endsWith('.js')) checkSource(`${source.slice(0, -3)}.ts`)
      } else {
        for (const extension of extensions) checkSource(source + extension)
      }
    })
    if (diagnostics.length) throw Error(diagnostics.join('\n'))
  }

  function readManifest(file) {
    if (!manifests.has(file)) manifests.set(file, JSON.parse(readFileSync(file, 'utf8')))
    return manifests.get(file)
  }

  function moduleSources(directory, entries, variables) {
    const sources = new Set()
    for (const entry of [entries].flat()) {
      const source = expandVariables(typeof entry === 'string' ? entry : entry?.source, variables)
      if (source === undefined) continue
      const candidate = path.resolve(directory, source)
      const name = path.basename(candidate)
      const star = name.lastIndexOf('*')
      if (star >= 0) {
        const folder = path.dirname(candidate)
        if (!existsSync(folder)) continue
        for (const file of readdirSync(folder)) {
          if (!file.startsWith('.') && file.startsWith(name.slice(0, star))) sources.add(path.join(folder, file))
        }
      } else {
        sources.add(candidate)
        for (const extension of extensions) sources.add(candidate + extension)
      }
    }
    return sources
  }

  function* includedManifests(directory, include, variables) {
    for (const entry of [include].flat()) {
      const expanded = expandVariables(entry, variables)
      if (expanded === undefined) continue
      const manifest = path.resolve(directory, expanded)
      const stat = statSync(manifest, { throwIfNoEntry: false })
      const included = stat?.isDirectory() ? path.join(manifest, 'manifest.json') : manifest
      if (stat && existsSync(included)) yield included
    }
  }

  function collectModules(directory, modules, sources, exclusions, variables) {
    for (const [name, entries] of Object.entries(modules ?? {})) {
      const destination = name === '~' ? exclusions : sources
      for (const source of moduleSources(directory, entries, variables)) destination.add(source)
    }
  }

  function checkSources(sources, exclusions) {
    for (const source of sources) {
      if (!exclusions.has(source)) checkSource(source)
    }
  }

  const variables = new Map(Object.entries(env))
  variables.set('NAME', path.basename(root))
  const visited = new Set()
  function collect(file, selectPlatform, buildVariables, sections, visited) {
    if (visited.has(file)) return
    visited.add(file)
    const directory = path.dirname(file)
    const manifest = readManifest(file)
    const platform = selectPlatform(manifest)
    const selected = platform ? [manifest, platform] : [manifest]
    for (const section of selected) collectBuild(directory, section.build, buildVariables)
    for (const section of selected) {
      sections.push({ directory, modules: section.modules })
      for (const included of includedManifests(directory, section.include, buildVariables)) {
        collect(included, selectPlatform, buildVariables, sections, visited)
      }
    }
  }

  if (target !== undefined) {
    const separator = target.indexOf('/')
    variables.set('PLATFORM', separator < 0 ? target : target.slice(0, separator))
    if (separator >= 0) variables.set('SUBPLATFORM', target.slice(separator + 1))
    const sections = []
    collect(input, (manifest) => platformSection(manifest.platforms, target), variables, sections, visited)
    const sources = new Set()
    const exclusions = new Set()
    for (const { directory, modules } of sections) {
      collectModules(directory, modules, sources, exclusions, variables)
    }
    checkSources(sources, exclusions)
    const name = expandVariables(variables.get('NAME'), variables)
    return { archiveName: name || path.basename(root) }
  }

  function checkManifest(file, inheritedExclusions, inheritedVariables) {
    if (visited.has(file)) return
    visited.add(file)
    const directory = path.dirname(file)
    const manifest = readManifest(file)
    function checkSection(section, exclusions, buildVariables) {
      collectBuild(directory, section.build, buildVariables)
      const includes = []
      const seen = new Set(visited)
      for (const included of includedManifests(directory, section.include, buildVariables)) {
        includes.push(included)
        collect(included, () => undefined, buildVariables, [], seen)
      }
      const sources = new Set()
      collectModules(directory, section.modules, sources, exclusions, buildVariables)
      for (const included of includes) checkManifest(included, exclusions, new Map(buildVariables))
      checkSources(sources, exclusions)
    }
    const exclusions = new Set(inheritedExclusions)
    const buildVariables = new Map(inheritedVariables)
    checkSection(manifest, exclusions, buildVariables)
    for (const platform of Object.values(manifest.platforms ?? {})) {
      checkSection(platform, new Set(exclusions), new Map(buildVariables))
    }
    visited.delete(file)
  }

  checkManifest(input, new Set(), variables)
}
