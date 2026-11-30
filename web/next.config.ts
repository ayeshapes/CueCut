import type { NextConfig } from 'next';
import { API_BASE, API_PREFIX } from './src/api/config';

const config: NextConfig = {
  // Browser calls to /api/v1/* are proxied to NEXT_PUBLIC_API_BASE (see src/api/config.ts).
  async rewrites() {
    return [{ source: `${API_PREFIX}/:path*`, destination: `${API_BASE}${API_PREFIX}/:path*` }];
  },
};

export default config;
