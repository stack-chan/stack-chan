import ts from 'typescript-syntax'

const hostInternal = (name) => name === 'http-server-service' || /^stackchan\/voice(?:\/|$)/.test(name)
const resourceMethods = new Set([
  'connectivity.findHub.open',
  'camera.open', 'audio.media.open', 'connectivity.localPeer.open', 'motion.acquireTorque', 'audio.record', 'scene.create',
])

function unwrap(expression) {
  while (expression && (ts.isParenthesizedExpression(expression) || ts.isAwaitExpression(expression)
    || ts.isNonNullExpression(expression) || ts.isAsExpression(expression) || ts.isSatisfiesExpression(expression))) {
    expression = expression.expression
  }
  return expression
}

function propertyCall(expression) {
  const call = unwrap(expression)
  if (call && ts.isCallExpression(call) && ts.isPropertyAccessExpression(call.expression)) return call.expression
}

function member(object, name) {
  if (!object || !ts.isObjectLiteralExpression(object)) return
  return object.properties.find((property) => property.name
    && (ts.isIdentifier(property.name) || ts.isStringLiteral(property.name)) && property.name.text === name)
}

function memberValue(property) {
  if (property && ts.isPropertyAssignment(property)) return property.initializer
  if (property && ts.isShorthandPropertyAssignment(property)) return property.name
  return property
}

export function checkImports(file, text) {
  const source = ts.createSourceFile(file, text, ts.ScriptTarget.Latest, true)
  const diagnostics = []
  let checker
  const checkedCaptures = new Set()
  const contextParameters = new Map()

  function declaration(node) {
    checker ??= ts.createProgram([file], { noLib: true, noResolve: true, allowJs: true, types: [] }, {
      ...ts.createCompilerHost({}),
      getSourceFile: (name) => name === source.fileName ? source : undefined,
    }).getTypeChecker()
    const symbol = ts.isShorthandPropertyAssignment(node.parent) && node.parent.name === node
      ? checker.getShorthandAssignmentValueSymbol(node.parent)
      : checker.getSymbolAtLocation(node)
    return symbol?.valueDeclaration
  }

  function resolveValue(node) {
    node = unwrap(node)
    if (!node || !ts.isIdentifier(node)) return node
    const binding = declaration(node)
    if (binding && ts.isVariableDeclaration(binding)) return unwrap(binding.initializer)
    return binding
  }

  function propertyOrigin(base, name) {
    if (!base) return
    if (base.path === null) return name === 'context' ? { ...base, path: '' } : undefined
    return { ...base, path: base.path ? `${base.path}.${name}` : name }
  }

  function bindingOrigin(binding, seen) {
    if (!binding || seen.has(binding)) return
    seen.add(binding)
    if (contextParameters.has(binding)) return { root: binding, path: contextParameters.get(binding) }
    if (ts.isVariableDeclaration(binding)) return origin(binding.initializer, seen)
    if (ts.isBindingElement(binding) && ts.isObjectBindingPattern(binding.parent) && !binding.dotDotDotToken) {
      const name = binding.propertyName ?? binding.name
      if (ts.isIdentifier(name) || ts.isStringLiteral(name)) {
        return propertyOrigin(bindingOrigin(binding.parent.parent, seen), name.text)
      }
    }
  }

  function origin(expression, seen = new Set()) {
    const node = unwrap(expression)
    if (!node) return
    if (ts.isIdentifier(node)) return bindingOrigin(declaration(node), seen)
    if (ts.isPropertyAccessExpression(node)) return propertyOrigin(origin(node.expression, seen), node.name.text)
    const target = propertyCall(node)
    if (!target) return
    const called = origin(target, seen)
    if (called?.path === 'camera.open') return { ...called, path: 'camera.open()' }
    if (called?.path === 'camera.open().value.capture') return { ...called, path: 'capture()', capture: node }
  }

  function diagnose(node, message) {
    const { line } = source.getLineAndCharacterOfPosition(node.getStart())
    diagnostics.push(`${file}:${line + 1}: ${message}`)
  }

  function checkMiniApps(setup) {
    const context = setup.parameters[0]
    if (!context || !setup.body) return
    function capturesContext(node) {
      if (ts.isTypeNode(node)) return false
      if (ts.isIdentifier(node) && origin(node)?.root === context) return true
      return ts.forEachChild(node, capturesContext)
    }
    function visitSetup(node) {
      if (ts.isCallExpression(node) && origin(node.expression)?.path === 'ui.miniApps.register') {
        const value = resolveValue(node.arguments[0])
        const create = resolveValue(memberValue(member(value, 'create'))) ?? value
        if (create && ts.isFunctionLike(create)) {
          if (create.parameters[0]) contextParameters.set(create.parameters[0], null)
          if (ts.forEachChild(create, capturesContext)) {
            diagnose(create, 'mini-app create() must use its own ({ context }) parameter instead of capturing the outer MOD context')
          }
        }
      }
      ts.forEachChild(node, visitSetup)
    }
    visitSetup(setup.body)
  }

  function discoverContexts(node) {
    if (ts.isCallExpression(node) && ts.isIdentifier(node.expression) && node.expression.text === 'defineMod') {
      const setup = resolveValue(memberValue(member(resolveValue(node.arguments[0]), 'setup')))
      if (setup && ts.isFunctionLike(setup) && setup.parameters[0]) {
        contextParameters.set(setup.parameters[0], '')
        checkMiniApps(setup)
      }
    }
    ts.forEachChild(node, discoverContexts)
  }

  function checkFrame(node) {
    const frame = ts.isPropertyAccessExpression(node) && node.name.text === 'value'
      ? origin(node)
      : ts.isBindingElement(node) ? bindingOrigin(node, new Set()) : undefined
    const capture = frame?.capture
    if (frame?.path !== 'capture().value' || !capture || checkedCaptures.has(capture)) return

    function isFrame(expression) {
      const value = origin(expression)
      return value?.path === 'capture().value' && value.capture === capture
    }
    function releasesFrame(node) {
      if (ts.isFunctionLike(node)) return false
      if (ts.isVariableDeclarationList(node) && (node.flags & ts.NodeFlags.Using)
        && node.declarations.some((binding) => isFrame(binding.initializer))) return true
      if (ts.isCallExpression(node)) {
        const target = unwrap(node.expression)
        if (ts.isPropertyAccessExpression(target) && target.name.text === 'close' && isFrame(target.expression)) {
          return true
        }
        if (ts.isElementAccessExpression(target) && ts.isPropertyAccessExpression(target.argumentExpression)
          && ts.isIdentifier(target.argumentExpression.expression) && target.argumentExpression.expression.text === 'Symbol'
          && target.argumentExpression.name.text === 'dispose' && isFrame(target.expression)) return true
      }
      return ts.forEachChild(node, releasesFrame)
    }
    let scope = capture.parent
    while (scope.parent && !ts.isFunctionLike(scope)) scope = scope.parent
    checkedCaptures.add(capture)
    if (!releasesFrame(ts.isFunctionLike(scope) ? scope.body : scope)) {
      diagnose(node, 'release CameraFrame with using frame = ... or frame.close()')
    }
  }

  function report(specifier) {
    if (!ts.isStringLiteralLike(specifier) || !hostInternal(specifier.text)) return
    diagnose(specifier, `use context for HTTP and voice; ${specifier.text} is type-only in MODs`)
  }
  function visit(node) {
    if (ts.isImportDeclaration(node)) {
      const clause = node.importClause
      const bindings = clause?.namedBindings
      const typesOnly = clause?.isTypeOnly || (!clause?.name && bindings && ts.isNamedImports(bindings)
        && bindings.elements.length > 0 && bindings.elements.every((item) => item.isTypeOnly))
      if (!typesOnly) report(node.moduleSpecifier)
    } else if (ts.isExportDeclaration(node) && node.moduleSpecifier) {
      const clause = node.exportClause
      const typesOnly = node.isTypeOnly || (clause && ts.isNamedExports(clause) && clause.elements.length > 0
        && clause.elements.every((item) => item.isTypeOnly))
      if (!typesOnly) report(node.moduleSpecifier)
    } else if (ts.isImportEqualsDeclaration(node) && !node.isTypeOnly && ts.isExternalModuleReference(node.moduleReference)) {
      if (node.moduleReference.expression) report(node.moduleReference.expression)
    } else if (ts.isCallExpression(node) && (node.expression.kind === ts.SyntaxKind.ImportKeyword
      || (ts.isIdentifier(node.expression) && node.expression.text === 'require')
      || (ts.isPropertyAccessExpression(node.expression) && node.expression.name.text === 'importNow'))) {
      if (node.arguments.length > 0) report(node.arguments[0])
    }
    if (contextParameters.size && ts.isExpressionStatement(node)) {
      const target = propertyCall(node.expression)
      if (resourceMethods.has(origin(target)?.path)) {
        diagnose(node, 'check the Result and manage the returned handle')
      }
    }
    if (contextParameters.size && (ts.isPropertyAccessExpression(node) || ts.isBindingElement(node))) checkFrame(node)
    ts.forEachChild(node, visit)
  }
  discoverContexts(source)
  visit(source)
  return diagnostics
}
