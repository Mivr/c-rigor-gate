set -eu
# T047: a graded binary whose closure never includes the gate's rt/platform.h (the static_asserts on the platform).
mkdir app
cat > app/BUCK <<'BUCK'
load("@gate//rules:c.bzl", "c_binary")

c_binary(name = "app", srcs = ["app.c"])
BUCK
cat > app/app.c <<'C'
int main(void) {
    return 0;
}
C
grep -q 'c_binary(name = "app"' app/BUCK
