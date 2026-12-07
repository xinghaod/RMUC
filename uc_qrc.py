import io
P = r"G:\dev\rm26_2027\src\qml\qml.qrc"
s = io.open(P, encoding="utf-8").read()
for f in ["DeployModePanel.qml", "ExchangePanelAerial.qml"]:
    for pat in [f"        <file>{f}</file>\n", f"    <file>{f}</file>\n", f"<file>{f}</file>\n"]:
        s = s.replace(pat, "")
io.open(P, "w", encoding="utf-8", newline="\n").write(s)
print("qrc 已清理")
