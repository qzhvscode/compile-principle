// PL/0 Lens VS Code extension: starts `pl0 lsp` over stdio.
const vscode = require("vscode");
const { LanguageClient, TransportKind } = require("vscode-languageclient/node");

let client;

function activate(context) {
  const configuration = vscode.workspace.getConfiguration("pl0");
  const command = configuration.get("executablePath", "pl0");
  const serverOptions = {
    command,
    args: ["lsp"],
    transport: TransportKind.stdio,
  };
  const clientOptions = {
    documentSelector: [{ scheme: "file", language: "pl0" }],
  };
  client = new LanguageClient("pl0-lens", "PL/0 Language Server", serverOptions, clientOptions);
  context.subscriptions.push(client.start());
}

function deactivate() {
  if (!client) return undefined;
  const stopping = client;
  client = undefined;
  return stopping.stop();
}

module.exports = { activate, deactivate };
