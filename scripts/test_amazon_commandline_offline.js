#!/usr/bin/env node
// Offline-only check of the recovered Amazon Ignition argument parser.
// It never connects to the TV and accepts no network target.

"use strict";

const childProcess = require("child_process");
const vm = require("vm");

const image = process.argv[2] || "analysis/partitions/APP.img";
const member =
  "Amazon/plugins/com.amazon.ignition.framework.javascript/static/1.8.3/" +
  "scripts/js/utils/commandLine.js";

const source = childProcess.execFileSync("7z", ["e", "-so", image, member], {
  encoding: "utf8",
});
const context = {};
vm.runInNewContext(source, context, { filename: member });

const samples = [
  "--overrideLocale=zz",
  "--clearStorage=false",
  "--blastHost=http://127.0.0.1:8000",
  "--sampleNumber=1.25 --sampleFlag --sampleText=offline",
];

for (const sample of samples) {
  context.commandLine.parseArgs(sample);
  console.log(`${sample} -> ${JSON.stringify(context.commandLine.args)}`);
}
