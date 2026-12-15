// Root manager bridge: one exec() for KernelSU and its forks, APatch, MMRL / WebUI X and the
// WebUI apps used with Magisk. They all take exec(cmd, optionsJson, callbackName) and answer in
// one of three ways: through window[callbackName](errno, stdout, stderr) (KernelSU, APatch;
// exec itself returns undefined), with a Promise, or with the result right away (an object, or
// the output as a string). A command is sent once: no answer within 30 s resolves as
// {code: 124, stderr: "timeout"} and a late answer is dropped. Only a bridge whose exec()
// refuses three arguments (it throws, so nothing ran) is asked again with the command alone.
let callbackCounter = 0;
const EXEC_TIMEOUT_MS = 30000;

function getBridge() {
  return (
    window.ksu ||
    window.kernelsu ||
    window.KernelSU ||
    window.WebUIX ||
    window.apatch ||
    window.mmrl ||
    null
  );
}

function firstDefined() {
  for (let i = 0; i < arguments.length; i += 1) {
    if (arguments[i] !== undefined && arguments[i] !== null) {
      return arguments[i];
    }
  }
}

function normalizeResult(result) {
  if (typeof result === "string") {
    return { code: 0, stdout: result, stderr: "" };
  }
  if (!result) {
    return { code: 1, stdout: "", stderr: "Empty bridge result" };
  }
  return {
    code: firstDefined(result.code, result.errno, 0),
    stdout: firstDefined(result.stdout, result.output, ""),
    stderr: firstDefined(result.stderr, result.error, ""),
  };
}

function callExec(bridge, command, options) {
  return new Promise((resolve, reject) => {
    const name = `exec_callback_${Date.now()}_${callbackCounter++}`;
    let timer;
    const finish = (settle, value) => {
      clearTimeout(timer);
      delete window[name];
      settle(value);
    };
    window[name] = (code, stdout, stderr) => finish(resolve, normalizeResult({ code, stdout, stderr }));
    let result;
    try {
      result = bridge.exec(command, JSON.stringify(options || {}), name);
    } catch (error) {
      try {
        result = bridge.exec(command);
      } catch (fallbackError) {
        finish(reject, fallbackError);
        return;
      }
    }
    if (result == null) {
      // (a callback already made during exec() has settled it: no timer then)
      if (window[name]) timer = setTimeout(() => finish(resolve, { code: 124, stdout: "", stderr: "timeout" }), EXEC_TIMEOUT_MS);
    } else {
      Promise.resolve(result).then((value) => finish(resolve, normalizeResult(value)), (error) => finish(reject, error));
    }
  });
}

async function exec(command, options) {
  const bridge = getBridge();
  if (!bridge || typeof bridge.exec !== "function") {
    return { code: 127, stdout: "", stderr: "No supported WebUI bridge detected" };
  }
  try {
    return await callExec(bridge, command, options);
  } catch (error) {
    return { code: 1, stdout: "", stderr: error instanceof Error ? error.message : String(error) };
  }
}

window.NeoZygiskWebUi = {
  exec,
};
