set -eu
cp -r "$CANARY_DIR/../_catalog/files/." .
# bg loses a translation: the msgstr of "Hello" is empty.
bash "$CANARY_DIR/../_edit/change" <<'EOF'
--- a/cat/a.bg.po
+++ b/cat/a.bg.po
@@ -3,7 +3,7 @@
 "Content-Type: text/plain; charset=UTF-8\n"

 msgid "Hello"
-msgstr "Здравей"
+msgstr ""

 msgid "Locker {0}"
 msgstr "Shkafche {0}"
EOF
