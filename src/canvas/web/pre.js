// Linked by Rndr's web build as a --pre-js. The page asks for the WebGPU adapter and device before main, holding main
// back with a run dependency until they arrive, so that Canvas::Context::CreateContext can stay synchronous. The device
// is left in Module.preinitializedWebGPUDevice, where context.cpp imports it. A device imported this way has no
// uncaptured-error callback on the C side, so its errors and its loss are reported here.
Module['preRun'] = Module['preRun'] || [];
if (typeof Module['preRun'] === 'function') {
    Module['preRun'] = [Module['preRun']];
}
Module['preRun'].push(function () {
    if (!navigator.gpu) {
        err('rndr: this browser has no WebGPU, so Canvas has no device');
        return;
    }
    addRunDependency('rndr-webgpu-device');
    navigator.gpu.requestAdapter().then(function (adapter) {
        if (!adapter) {
            throw new Error('the browser found no WebGPU adapter');
        }
        return adapter.requestDevice();
    }).then(function (device) {
        device.addEventListener('uncapturederror', function (event) {
            err('rndr: WebGPU error: ' + event.error.message);
        });
        device.lost.then(function (info) {
            err('rndr: the WebGPU device was lost (' + info.reason + '): ' + info.message);
        });
        Module['preinitializedWebGPUDevice'] = device;
    }).catch(function (error) {
        err('rndr: no WebGPU device for Canvas: ' + error);
    }).finally(function () {
        removeRunDependency('rndr-webgpu-device');
    });
});
