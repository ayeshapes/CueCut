import { defineConfig, globalIgnores } from 'eslint/config';
import nextVitals from 'eslint-config-next/core-web-vitals';
import nextTs from 'eslint-config-next/typescript';

export default defineConfig([
  ...nextVitals,
  ...nextTs,
  // Money is integer arithmetic only (README: non-negotiable rules).
  {
    files: ['src/lib/money.ts'],
    rules: {
      'no-restricted-syntax': [
        'error',
        { selector: "BinaryExpression[operator='/']", message: 'No division in money code.' },
        { selector: "AssignmentExpression[operator='/=']", message: 'No division in money code.' },
        { selector: "CallExpression[callee.property.name='toFixed']", message: 'No toFixed on money.' },
        { selector: "CallExpression[callee.name=/^(parseFloat|Number)$/]", message: 'No Number()/parseFloat on money.' },
        { selector: "CallExpression[callee.object.name='Math']", message: 'No Math.* on money.' },
      ],
    },
  },
  // schema.d.ts is generated; mock/ is its own package with its own tooling.
  globalIgnores(['.next/**', 'next-env.d.ts', 'mock/**', 'src/api/schema.d.ts']),
]);
