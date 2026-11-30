// The one error envelope (docs/specs/errors.md, spec schema ErrorResponse).
import type { components } from '../../src/api/index';

type ErrorCode = components['schemas']['ErrorCode'];
export type ErrorResponse = components['schemas']['ErrorResponse'];

// Numeric values are the engine StatusCode values; HTTP statuses are the
// mapping stated in the spec's `Error` response.
const TABLE: Record<ErrorCode, { value: number; http: number }> = {
  INVALID_ARGUMENT: { value: 1, http: 400 },
  NOT_FOUND: { value: 2, http: 404 },
  ALREADY_EXISTS: { value: 3, http: 409 },
  CONSTRAINT_VIOLATION: { value: 4, http: 422 },
  INFEASIBLE: { value: 5, http: 422 },
  INTERNAL: { value: 6, http: 500 },
  IO_ERROR: { value: 7, http: 503 },
};

export function httpStatus(code: ErrorCode): number {
  return TABLE[code].http;
}

export function envelope(code: ErrorCode, message: string, context?: string): ErrorResponse {
  const error: ErrorResponse['error'] = { code, code_value: TABLE[code].value, message };
  if (context !== undefined) error.context = context;
  return { error };
}

export class ApiError extends Error {
  constructor(
    readonly code: ErrorCode,
    message: string,
    readonly context?: string,
  ) {
    super(message);
  }
}
