// schema_check.mjs - a small JSON Schema checker for the e2e tests.
//
// Covers exactly the keywords docs/schemas uses (test_schemas.c keeps them portable):
// type, anyOf, enum, const, properties, required, items, minItems, maxItems, minimum,
// maximum, additionalProperties: false, minLength, maxLength, pattern, uniqueItems.
// "format" and "description" are annotations and are not checked. An unknown keyword is
// an error, so a new keyword in a schema cannot be silently ignored here.
//
// validate(schema, value) returns a list of "path: problem" strings (empty = valid).

const KNOWN = new Set([
  "type", "anyOf", "enum", "const", "properties", "required", "items", "minItems", "maxItems",
  "minimum", "maximum", "additionalProperties", "minLength", "maxLength", "pattern",
  "uniqueItems", "format", "description", "default",
]);

function typeOf(v) {
  if (v === null) return "null";
  if (Array.isArray(v)) return "array";
  if (typeof v === "number") return Number.isInteger(v) ? "integer" : "number";
  return typeof v; // "string", "boolean", "object"
}

function typeMatches(want, v) {
  const got = typeOf(v);
  return want === got || (want === "number" && got === "integer");
}

export function validate(schema, value, path = "$") {
  const problems = [];
  for (const k of Object.keys(schema)) {
    if (!KNOWN.has(k)) problems.push(`${path}: schema keyword "${k}" not supported by schema_check.mjs`);
  }
  if (schema.type !== undefined && !typeMatches(schema.type, value)) {
    problems.push(`${path}: expected ${schema.type}, got ${typeOf(value)}`);
    return problems;
  }
  if (schema.anyOf) {
    if (!schema.anyOf.some((s) => validate(s, value, path).length === 0)) {
      problems.push(`${path}: matches none of anyOf (${typeOf(value)})`);
    }
  }
  if (schema.enum && !schema.enum.some((e) => e === value)) problems.push(`${path}: ${JSON.stringify(value)} not in enum`);
  if ("const" in schema && schema.const !== value) problems.push(`${path}: expected const ${JSON.stringify(schema.const)}`);
  if (typeof value === "number") {
    if (schema.minimum !== undefined && value < schema.minimum) problems.push(`${path}: ${value} < minimum ${schema.minimum}`);
    if (schema.maximum !== undefined && value > schema.maximum) problems.push(`${path}: ${value} > maximum ${schema.maximum}`);
  }
  if (typeof value === "string") {
    const n = [...value].length; // characters, not UTF-16 units
    if (schema.minLength !== undefined && n < schema.minLength) problems.push(`${path}: shorter than ${schema.minLength}`);
    if (schema.maxLength !== undefined && n > schema.maxLength) problems.push(`${path}: longer than ${schema.maxLength}`);
    if (schema.pattern !== undefined && !new RegExp(schema.pattern, "u").test(value)) problems.push(`${path}: does not match ${schema.pattern}`);
  }
  if (Array.isArray(value)) {
    if (schema.minItems !== undefined && value.length < schema.minItems) problems.push(`${path}: fewer than ${schema.minItems} items`);
    if (schema.maxItems !== undefined && value.length > schema.maxItems) problems.push(`${path}: more than ${schema.maxItems} items`);
    if (schema.uniqueItems && new Set(value.map((x) => JSON.stringify(x))).size !== value.length) problems.push(`${path}: items repeat`);
    if (schema.items) value.forEach((x, i) => problems.push(...validate(schema.items, x, `${path}[${i}]`)));
  }
  if (typeOf(value) === "object") {
    for (const r of schema.required ?? []) if (!(r in value)) problems.push(`${path}: missing required "${r}"`);
    for (const [k, v] of Object.entries(value)) {
      if (schema.properties && k in schema.properties) problems.push(...validate(schema.properties[k], v, `${path}.${k}`));
      else if (schema.additionalProperties === false) problems.push(`${path}: unexpected property "${k}"`);
    }
  }
  return problems;
}
