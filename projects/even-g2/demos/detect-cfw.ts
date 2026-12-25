#!/usr/bin/env bun

import { G2Session, querySettings } from "g2-kit/ble";
import { describeDiag, queryGlasslyCfw, REQUIRED_REVISION } from "./glassly-cfw";

const session = await G2Session.open();

const settings = await querySettings(session, 100);
if (settings) {
  console.log(`firmware: L=${settings.leftSoftwareVersion} R=${settings.rightSoftwareVersion}`);
}

const cfw = await queryGlasslyCfw(session, 101);
if (!cfw) {
  console.log("no CFW capability field — stock firmware (or pre-caps CFW build)");
} else {
  console.log(`CFW detected: ${cfw.raw}`);
  const state = cfw.revision >= REQUIRED_REVISION ? "" : " — older than the demos here expect";
  console.log(`  revision ${cfw.revision} (required: ${REQUIRED_REVISION})${state}`);
  console.log(`  ${describeDiag(cfw.diag)}`);
}

await session.close();
process.exit(0);
