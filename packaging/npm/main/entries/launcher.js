"use strict";

const { spawnSync } = require("node:child_process");
const path = require("node:path");

const PLATFORM_PACKAGES = {
  "linux-x64": "cognity-linux-x64",
  "linux-arm64": "cognity-linux-arm64",
  "darwin-x64": "cognity-darwin-x64",
  "darwin-arm64": "cognity-darwin-arm64",
  "win32-x64": "cognity-win32-x64",
};

function run(binaryName) {
  const platformKey = `${process.platform}-${process.arch}`;
  const packageName = PLATFORM_PACKAGES[platformKey];
  if (!packageName) {
    console.error(`cognity: unsupported platform ${platformKey}`);
    process.exit(1);
  }

  let packageRoot;
  try {
    packageRoot = path.dirname(require.resolve(`${packageName}/package.json`));
  } catch {
    console.error(`cognity: missing platform package ${packageName}`);
    console.error("Reinstall cognity for this platform.");
    process.exit(1);
  }

  const fileName =
    process.platform === "win32" ? `${binaryName}.exe` : binaryName;
  const binary = path.join(packageRoot, "bin", fileName);
  const result = spawnSync(binary, process.argv.slice(2), { stdio: "inherit" });
  if (result.error) {
    console.error(`cognity: failed to run ${fileName}: ${result.error.message}`);
    process.exit(1);
  }
  if (result.signal) {
    process.kill(process.pid, result.signal);
    return;
  }
  process.exit(result.status === null ? 1 : result.status);
}

module.exports = { run };
