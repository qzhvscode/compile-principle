"""将零依赖调试适配器封装为标准 VSIX（只使用 Python 标准库）。"""
import json
from pathlib import Path
import sys
from zipfile import ZipFile, ZIP_DEFLATED

# 保留重定向日志中的中文目录名。
if not sys.stdout.isatty():
    sys.stdout.reconfigure(encoding="utf-8")

base = Path(__file__).resolve().parent
pkg = json.loads((base / "package.json").read_text(encoding="utf-8"))
name, version, pub = (pkg[k] for k in ("name", "version", "publisher"))
archive = base / f"{name}-{version}.vsix"
manifest = f'''<?xml version="1.0" encoding="utf-8"?>
<PackageManifest Version="2.0.0" xmlns="http://schemas.microsoft.com/developer/vsx-schema/2011">
<Metadata>
<Identity Language="zh-CN" Id="{name}" Version="{version}" Publisher="{pub}"/>
<DisplayName>{pkg["displayName"]}</DisplayName><Description xml:space="preserve">{pkg["description"]}</Description>
<Categories>Debuggers</Categories><Properties>
<Property Id="Microsoft.VisualStudio.Code.Engine" Value="{pkg['engines']['vscode']}"/>
<Property Id="Microsoft.VisualStudio.Code.ExtensionKind" Value="workspace"/>
</Properties></Metadata>
<Installation><InstallationTarget Id="Microsoft.VisualStudio.Code"/></Installation><Dependencies/>
<Assets><Asset Type="Microsoft.VisualStudio.Code.Manifest" Path="extension/package.json" Addressable="true"/></Assets>
</PackageManifest>'''
types = '''<?xml version="1.0" encoding="utf-8"?>
<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">
<Default Extension="json" ContentType="application/json"/><Default Extension="js" ContentType="application/javascript"/>
<Default Extension="vsixmanifest" ContentType="text/xml"/></Types>'''
with ZipFile(archive, "w", ZIP_DEFLATED) as z:
    z.writestr("extension.vsixmanifest", manifest)
    z.writestr("[Content_Types].xml", types)
    for file in ("package.json", "adapter.js", "session.js", "extension.js"):
        z.write(base / file, "extension/" + file)
print(archive)
