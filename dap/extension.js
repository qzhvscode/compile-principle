const vscode = require('vscode');
const path = require('node:path');

exports.activate = context => {
  const adapter = path.join(context.extensionPath, 'adapter.js');
  const factory = {
    createDebugAdapterDescriptor() {
      return new vscode.DebugAdapterExecutable(process.execPath, [adapter], {
        env: { ...process.env, ELECTRON_RUN_AS_NODE: '1' }
      });
    }
  };
  context.subscriptions.push(vscode.debug.registerDebugAdapterDescriptorFactory('pl0-lens', factory));
};
