// Loads docs/specs/api-v0-draft.yaml and validates bodies against it, so the
// mock cannot drift from the contract. OpenAPI 3.1 schemas are JSON Schema
// 2020-12, so Ajv's 2020 build checks them directly.
import { readFileSync } from 'node:fs';
import Ajv2020 from 'ajv/dist/2020.js';
import addFormats from 'ajv-formats';
import { parse } from 'yaml';

export const SPEC_FILE = new URL('../../../docs/specs/api-v0-draft.yaml', import.meta.url);

type AjvCtor = typeof Ajv2020;
const AjvClass: AjvCtor = (Ajv2020 as unknown as { default?: AjvCtor }).default ?? Ajv2020;
const addFormatsFn = ((addFormats as unknown as { default?: typeof addFormats }).default ??
  addFormats) as typeof addFormats;

interface ResponseObject {
  $ref?: string;
  content?: Record<string, { schema?: { $ref?: string } }>;
}
interface SpecDoc {
  paths: Record<string, Record<string, { responses?: Record<string, ResponseObject> }>>;
  components: { schemas: Record<string, unknown>; responses: Record<string, ResponseObject> };
}

export class Contract {
  private readonly spec: SpecDoc;
  private readonly ajv: InstanceType<AjvCtor>;
  private readonly cache = new Map<string, ReturnType<InstanceType<AjvCtor>['compile']>>();

  constructor(specFile: URL | string = SPEC_FILE) {
    this.spec = parse(readFileSync(specFile, 'utf8')) as SpecDoc;
    this.ajv = new AjvClass({ strict: true, strictTypes: false, allErrors: true, allowUnionTypes: true });
    addFormatsFn(this.ajv);
    // The spec says int32/int64; JavaScript numbers are exact up to 2^53-1,
    // and the spec bounds every int64 to that.
    this.ajv.addFormat('int32', {
      type: 'number',
      validate: (n: number) => Number.isInteger(n) && n >= -2147483648 && n <= 2147483647,
    });
    this.ajv.addFormat('int64', { type: 'number', validate: (n: number) => Number.isSafeInteger(n) });
    const defs = JSON.parse(
      JSON.stringify(this.spec.components.schemas).replaceAll('#/components/schemas/', '#/$defs/'),
    ) as Record<string, unknown>;
    this.ajv.addSchema({ $id: 'https://cuecut.invalid/api-v0.json', $defs: defs });
  }

  /** Names of all schemas in the document. */
  schemaNames(): string[] {
    return Object.keys(this.spec.components.schemas);
  }

  /** Validate a body against a named component schema. Returns error strings; empty means valid. */
  validateSchema(name: string, body: unknown): string[] {
    let fn = this.cache.get(name);
    if (!fn) {
      fn = this.ajv.compile({ $ref: `https://cuecut.invalid/api-v0.json#/$defs/${name}` });
      this.cache.set(name, fn);
    }
    if (fn(body)) return [];
    return (fn.errors ?? []).map((e) => `${e.instancePath || '(root)'} ${e.message ?? 'invalid'}`);
  }

  /**
   * Validate a response body for `method` on a spec path such as `/jobs/{id}`.
   * A status the spec does not declare for that operation is itself a violation.
   * A path that is not in the spec may only answer with the error envelope.
   */
  validateResponse(method: string, specPath: string, status: number, body: unknown): string[] {
    const op = this.spec.paths[specPath]?.[method.toLowerCase()];
    if (!op) {
      return status >= 400
        ? this.validateSchema('ErrorResponse', body)
        : [`${method} ${specPath} is not an endpoint in the contract`];
    }
    let resp = op.responses?.[String(status)];
    if (!resp) return [`status ${status} is not declared for ${method} ${specPath}`];
    if (resp.$ref) {
      const name = resp.$ref.split('/').pop() as string;
      const target = this.spec.components.responses[name];
      if (!target) return [`unresolved response ${resp.$ref}`];
      resp = target;
    }
    const ref = resp.content?.['application/json']?.schema?.$ref;
    if (!ref) return [`no JSON schema declared for ${status} ${method} ${specPath}`];
    return this.validateSchema(ref.split('/').pop() as string, body);
  }
}

let shared: Contract | undefined;
export function loadContract(): Contract {
  shared ??= new Contract();
  return shared;
}
