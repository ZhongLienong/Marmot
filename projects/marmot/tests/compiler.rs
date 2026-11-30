//! End-to-end runs of `marmot` against a real compiler. Set MARMOTC to the
//! compiler (marmotc) to run them; without it they are skipped.
//!
//! The package commands' expected results below (lockfile entries, vendored
//! trees, output) were first checked against the compiler's own package
//! manager on identical projects, before it was removed.

use std::collections::BTreeMap;
use std::path::{Path, PathBuf};
use std::process::{Command, Output};
use std::sync::atomic::{AtomicUsize, Ordering};

mod lsp;

#[cfg(any(target_os = "windows", target_os = "linux"))]
mod standalone;

struct Project(PathBuf);

impl Drop for Project {
    fn drop(&mut self) {
        let _ = std::fs::remove_dir_all(&self.0);
    }
}

impl Project {
    fn new(name: &str) -> Project {
        static COUNTER: AtomicUsize = AtomicUsize::new(0);
        let root = std::env::temp_dir().join(format!(
            "marmot-tool-e2e-{name}-{}-{}",
            std::process::id(),
            COUNTER.fetch_add(1, Ordering::SeqCst)
        ));
        let _ = std::fs::remove_dir_all(&root);
        std::fs::create_dir_all(&root).unwrap();
        Project(root)
    }

    fn path(&self, relative: &str) -> PathBuf {
        self.0.join(relative)
    }

    fn write(&self, relative: &str, contents: &str) {
        let path = self.path(relative);
        std::fs::create_dir_all(path.parent().unwrap()).unwrap();
        std::fs::write(path, contents).unwrap();
    }

    fn read(&self, relative: &str) -> String {
        std::fs::read_to_string(self.path(relative)).unwrap()
    }
}

fn compiler() -> Option<PathBuf> {
    let compiler = std::env::var_os("MARMOTC")
        .filter(|value| !value.is_empty())
        .map(PathBuf::from);
    if compiler.is_none() {
        eprintln!("skipped: set MARMOTC to the compiler to run the end-to-end tests");
    }
    compiler
}

fn prelude() -> PathBuf {
    Path::new(env!("CARGO_MANIFEST_DIR"))
        .join("../..")
        .join("projects")
        .join("marmotstdlib")
        .join("MarmotPrelude")
}

/// A project that depends on a package found through its `marmot_path`
/// registry, which in turn depends on a second package. The registry also
/// has an older Greeter and an unrelated package.
fn greeter_project(name: &str) -> Project {
    let project = Project::new(name);
    project.write(
        "project.marmot",
        "# The greeting app.\n[project]\nname = \"Greet\"\nentry = \"src/Main\"\nmarmot_path = [\"registry\"]\nregistries = []\n\n[dependencies]\nGreeter = \"^1.0.0\"\n",
    );
    project.write(
        "src/Main/Main.mmt",
        "\n\nimport\n{\n    IO,\n    Greeter,\n}\n\nIO::PrintLine(Greeter::Hello(\"plan\"));\n",
    );
    project.write(
        "registry/Greeter/package.marmot",
        "[package]\nname = \"Greeter\"\nversion = \"1.2.0\"\n\n[package.modules]\nmain = \"Greeter\"\nexports = [\"Greeter\"]\n\n[dependencies]\nPunctuation = \"^1.0.0\"\n",
    );
    project.write(
        "registry/Greeter/Greeter/Greeter.mmt",
        "\nexport { Hello }\n\nimport { Punctuation }\n\ndef Hello = fn(name: Text) -> Text => \"hello, \" ++ name ++ Punctuation::Mark();\n",
    );
    project.write(
        "registry/Greeter/docs/notes.txt",
        "copied with the package, but not part of its checksum\n",
    );
    project.write(
        "registry/GreeterOld/package.marmot",
        "[package]\nname = \"Greeter\"\nversion = \"1.0.5\"\n\n[dependencies]\nPunctuation = \"^1.0.0\"\n",
    );
    project.write(
        "registry/Punctuation/package.marmot",
        "[package]\nname = \"Punctuation\"\nversion = \"1.0.0\"\n\n[package.modules]\nmain = \"Punctuation\"\nexports = [\"Punctuation\"]\n",
    );
    project.write(
        "registry/Punctuation/Punctuation/Punctuation.mmt",
        "\nexport { Mark }\n\ndef Mark = fn() -> Text => \"!\";\n",
    );
    project.write(
        "registry/Shout/package.marmot",
        "[package]\nname = \"Shout\"\nversion = \"0.3.1\"\n",
    );
    project
}

fn run(program: &Path, directory: &Path, args: &[&str], compiler: &Path) -> Output {
    Command::new(program)
        .args(args)
        .current_dir(directory)
        .env("MARMOTC", compiler)
        .env("MARMOT_PATH", prelude())
        .output()
        .unwrap()
}

fn marmot(compiler: &Path, directory: &Path, args: &[&str]) -> Output {
    run(
        Path::new(env!("CARGO_BIN_EXE_marmot")),
        directory,
        args,
        compiler,
    )
}

/// The explicit VM supplied by the repository gate, or an installed sibling.
fn vm(compiler: &Path) -> PathBuf {
    std::env::var_os("MARMOTVM")
        .map(PathBuf::from)
        .unwrap_or_else(|| {
            compiler.with_file_name(format!("marmotvm{}", std::env::consts::EXE_SUFFIX))
        })
}

fn stdlib_name() -> String {
    format!(
        "{}marmotstdlib{}",
        std::env::consts::DLL_PREFIX,
        std::env::consts::DLL_SUFFIX
    )
}

fn stdlib(compiler: &Path) -> PathBuf {
    let vm = vm(compiler);
    let preset = vm.parent().unwrap().parent().unwrap();
    let project = preset.parent().unwrap();
    if project.file_name().is_some_and(|name| name == "marmotvm") {
        project.parent().unwrap().join("marmotstdlib")
            .join(preset.file_name().unwrap()).join("out").join(stdlib_name())
    } else {
        vm.with_file_name(stdlib_name())
    }
}

fn marmotc(compiler: &Path, directory: &Path, args: &[&str]) -> Output {
    run(compiler, directory, args, compiler)
}

fn text(bytes: &[u8]) -> String {
    String::from_utf8_lossy(bytes).replace("\r\n", "\n")
}

fn succeeded(output: &Output) -> &Output {
    assert!(
        output.status.success(),
        "{}{}",
        text(&output.stdout),
        text(&output.stderr)
    );
    output
}

fn stdout(project: &Project, output: &Output) -> String {
    text(&output.stdout).replace(&project.0.display().to_string(), "<root>")
}

fn lockfile(project: &Project) -> toml_edit::DocumentMut {
    project.read("marmot.lock").parse().unwrap()
}

/// A lockfile's packages by name: version, source and dependencies.
fn locked(project: &Project) -> BTreeMap<String, (String, String, Vec<String>)> {
    lockfile(project)
        .get("package")
        .and_then(toml_edit::Item::as_array_of_tables)
        .map(|entries| {
            entries
                .iter()
                .map(|entry| {
                    let field = |key: &str| entry[key].as_str().unwrap().to_string();
                    let dependencies = entry["dependencies"]
                        .as_array()
                        .unwrap()
                        .iter()
                        .map(|value| value.as_str().unwrap().to_string())
                        .collect();
                    (
                        field("name"),
                        (field("version"), field("source"), dependencies),
                    )
                })
                .collect()
        })
        .unwrap_or_default()
}

fn sha256(bytes: &[u8]) -> String {
    use sha2::{Digest, Sha256};
    format!(
        "sha256:{}",
        Sha256::digest(bytes)
            .iter()
            .map(|byte| format!("{byte:02x}"))
            .collect::<String>()
    )
}

fn files_under(root: &Path) -> Vec<String> {
    fn walk(root: &Path, directory: &Path, files: &mut Vec<String>) {
        let Ok(entries) = std::fs::read_dir(directory) else {
            return;
        };
        for entry in entries.flatten() {
            let path = entry.path();
            if path.is_dir() {
                walk(root, &path, files);
            } else {
                files.push(
                    path.strip_prefix(root)
                        .unwrap()
                        .to_string_lossy()
                        .replace('\\', "/"),
                );
            }
        }
    }
    let mut files = Vec::new();
    walk(root, root, &mut files);
    files.sort();
    files
}

#[test]
fn install_resolves_vendors_and_locks() {
    let Some(compiler) = compiler() else { return };
    let project = greeter_project("install");

    let installed = marmot(&compiler, &project.0, &["install"]);
    succeeded(&installed);
    assert_eq!(
        stdout(&project, &installed),
        format!(
            "Installed 2 package(s); lockfile updated at <root>{}marmot.lock\nGreeter@1.2.0\n  Punctuation@1.0.0\n",
            std::path::MAIN_SEPARATOR
        )
    );
    assert_eq!(
        locked(&project),
        BTreeMap::from([
            (
                "Greeter".to_string(),
                (
                    "1.2.0".to_string(),
                    "local:packages/Greeter-1.2.0".to_string(),
                    vec!["Punctuation@1.0.0".to_string()]
                )
            ),
            (
                "Punctuation".to_string(),
                (
                    "1.0.0".to_string(),
                    "local:packages/Punctuation-1.0.0".to_string(),
                    Vec::new()
                )
            ),
        ])
    );
    assert_eq!(
        lockfile(&project)["metadata"]["manifest_checksum"].as_str(),
        Some(sha256(project.read("project.marmot").as_bytes()).as_str())
    );
    assert_eq!(
        files_under(&project.path("packages")),
        vec![
            "Greeter-1.2.0/Greeter/Greeter.mmt",
            "Greeter-1.2.0/docs/notes.txt",
            "Greeter-1.2.0/package.marmot",
            "Punctuation-1.0.0/Punctuation/Punctuation.mmt",
            "Punctuation-1.0.0/package.marmot",
        ]
    );

    // A current lockfile is read, not rewritten.
    let lock = project.read("marmot.lock");
    succeeded(&marmot(&compiler, &project.0, &["check"]));
    assert_eq!(project.read("marmot.lock"), lock);
}

#[test]
fn installing_a_dependency_records_it_and_keeps_the_manifest() {
    let Some(compiler) = compiler() else { return };
    let project = greeter_project("add");

    let added = marmot(&compiler, &project.0, &["install", "Shout"]);
    succeeded(&added);
    assert!(stdout(&project, &added).contains("Added dependency Shout ^0.3.1\n"));
    let manifest = project.read("project.marmot");
    assert!(manifest.starts_with("# The greeting app.\n"), "{manifest}");
    assert!(manifest.contains("Shout = \"^0.3.1\""), "{manifest}");
    assert!(locked(&project).contains_key("Shout"));

    let pinned = greeter_project("pin");
    succeeded(&marmot(
        &compiler,
        &pinned.0,
        &["install", "Greeter", "--version", "~1.0.0"],
    ));
    assert_eq!(locked(&pinned)["Greeter"].0, "1.0.5");
}

#[test]
fn update_list_and_remove() {
    let Some(compiler) = compiler() else { return };
    let project = greeter_project("manage");
    succeeded(&marmot(&compiler, &project.0, &["install"]));

    let listed = marmot(&compiler, &project.0, &["list"]);
    assert_eq!(
        stdout(&project, succeeded(&listed)),
        "Greeter@1.2.0\n  Punctuation@1.0.0\n"
    );

    project.write(
        "registry/GreeterNew/package.marmot",
        "[package]\nname = \"Greeter\"\nversion = \"1.3.0\"\n\n[dependencies]\nPunctuation = \"^1.0.0\"\n",
    );
    let updated = marmot(&compiler, &project.0, &["update"]);
    assert_eq!(
        stdout(&project, succeeded(&updated)),
        "Updated packages:\nGreeter: 1.2.0 -> 1.3.0\n"
    );

    let not_direct = marmot(&compiler, &project.0, &["update", "Punctuation"]);
    assert!(!not_direct.status.success());
    assert!(text(&not_direct.stderr).contains("Package 'Punctuation' is not a direct dependency."));

    let removed = marmot(&compiler, &project.0, &["remove", "Greeter"]);
    assert_eq!(
        stdout(&project, succeeded(&removed)),
        "Removed dependency Greeter\n"
    );
    assert!(!project.path("packages/Greeter-1.3.0").exists());
    assert!(!locked(&project).contains_key("Greeter"));
}

#[test]
fn run_check_build_and_the_plan_handoff() {
    let Some(compiler) = compiler() else { return };
    let project = greeter_project("run");

    // marmotc builds into target/, mirroring the entry's path, and marmotvm runs it.
    let ran = marmot(&compiler, &project.0, &["run"]);
    assert_eq!(text(&succeeded(&ran).stdout), "hello, plan!\n");
    assert!(project.path("target/src/Main.mmc").exists());
    assert!(!project.path("src/Main.mmc").exists());

    let suffix = std::env::consts::EXE_SUFFIX;
    let independent_compiler = project.path(&format!("build/marmotc/dev/out/marmotc{suffix}"));
    let independent_vm = project.path(&format!("build/marmotvm/dev/out/marmotvm{suffix}"));
    let independent_stdlib = project.path(&format!("build/marmotstdlib/dev/out/{}", stdlib_name()));
    std::fs::create_dir_all(independent_compiler.parent().unwrap()).unwrap();
    std::fs::create_dir_all(independent_vm.parent().unwrap()).unwrap();
    std::fs::create_dir_all(independent_stdlib.parent().unwrap()).unwrap();
    std::fs::copy(&compiler, &independent_compiler).unwrap();
    std::fs::copy(vm(&compiler), independent_vm).unwrap();
    std::fs::copy(stdlib(&compiler), independent_stdlib).unwrap();
    let discovered = Command::new(env!("CARGO_BIN_EXE_marmot"))
        .args(["run", "--rebuild"])
        .current_dir(&project.0)
        .env("MARMOTC", independent_compiler)
        .env_remove("MARMOTVM")
        .env_remove("MARMOTSTDLIB")
        .env("MARMOT_PATH", prelude())
        .output()
        .unwrap();
    assert_eq!(text(&succeeded(&discovered).stdout), "hello, plan!\n");

    // The tool's plan is all the compiler needs, and the .mmc all the VM needs.
    succeeded(&marmot(&compiler, &project.0, &["plan", "-o", "plan.json"]));
    succeeded(&marmotc(
        &compiler,
        &project.0,
        &["build", "--plan", "plan.json", "-o", "direct.mmc"],
    ));
    let direct = run(
        &vm(&compiler),
        &project.0,
        &["run", "direct.mmc"],
        &compiler,
    );
    assert_eq!(text(&succeeded(&direct).stdout), "hello, plan!\n");

    // Without the plan, the compiler knows nothing of the project's packages.
    let bare = marmotc(&compiler, &project.0, &["check", "src/Main/Main.mmt"]);
    assert!(!bare.status.success());
    assert!(text(&bare.stderr).contains("Could not resolve import: Greeter"));

    let checked = marmot(
        &compiler,
        &project.0,
        &["check", "src/Main/Main.mmt", "--format", "json"],
    );
    let report: serde_json::Value = serde_json::from_slice(&succeeded(&checked).stdout).unwrap();
    assert_eq!(report["success"], serde_json::Value::Bool(true));

    succeeded(&marmot(&compiler, &project.0, &["build"]));
    assert!(project.path("src/Main.mmc").exists());
}

#[test]
fn an_installed_tool_uses_its_siblings_and_installed_prelude() {
    let Some(compiler) = compiler() else { return };
    let project = Project::new("installed-tool");
    let suffix = std::env::consts::EXE_SUFFIX;
    let bin = project.path("install/bin");
    std::fs::create_dir_all(&bin).unwrap();
    let tool = bin.join(format!("marmot{suffix}"));
    std::fs::copy(env!("CARGO_BIN_EXE_marmot"), &tool).unwrap();
    std::fs::copy(&compiler, bin.join(format!("marmotc{suffix}"))).unwrap();
    std::fs::copy(vm(&compiler), bin.join(format!("marmotvm{suffix}"))).unwrap();
    std::fs::copy(stdlib(&compiler), bin.join(stdlib_name())).unwrap();
    project.write(
        "install/MarmotPrelude/Installed/Installed.mmt",
        "\nexport { Value }\ndef Value = 42;\n",
    );
    project.write("Main/Main.mmt", "\nimport { Installed }\nforeign \"MARMOT_FFI_Print\" Print : fn(Text) -> Unit from \"marmotstdlib\";\nPrint(Installed::Value as Text);\n");
    let invoke = |command| {
        Command::new(&tool)
            .args([command, "Main/Main.mmt"])
            .current_dir(&project.0)
            .env_remove("MARMOTC")
            .env_remove("MARMOTVM")
            .env_remove("MARMOTSTDLIB")
            .env("MARMOT_PATH", project.path("install/MarmotPrelude"))
            .output()
            .unwrap()
    };
    let planned = invoke("plan");
    let plan: serde_json::Value = serde_json::from_slice(&succeeded(&planned).stdout).unwrap();
    assert_eq!(
        plan["search_paths"],
        serde_json::json!([project.0, project.path("install").join("MarmotPrelude")])
    );
    assert_eq!(text(&succeeded(&invoke("run")).stdout), "42");
}

#[test]
fn a_compile_error_comes_back_with_the_compilers_exit_status() {
    let Some(compiler) = compiler() else { return };
    let project = greeter_project("error");
    project.write("src/Main/Main.mmt", "\ndef broken = ;\n");

    let checked = marmot(&compiler, &project.0, &["check"]);
    assert!(!checked.status.success());
    assert!(text(&checked.stderr).contains("Parser Error"));
}

fn check_json(
    compiler: &Path,
    project: &Project,
    file: &str,
    marmot_path: &Path,
) -> serde_json::Value {
    let output = Command::new(env!("CARGO_BIN_EXE_marmot"))
        .args(["check", file, "--format", "json"])
        .current_dir(&project.0)
        .env("MARMOTC", compiler)
        .env("MARMOT_PATH", marmot_path)
        .output()
        .unwrap();
    let report: serde_json::Value = serde_json::from_slice(&output.stdout)
        .unwrap_or_else(|_| panic!("{}{}", text(&output.stdout), text(&output.stderr)));
    report
}

#[test]
fn duplicate_module_names_in_the_project_and_marmot_path_are_ambiguous() {
    let Some(compiler) = compiler() else { return };
    let project = Project::new("precedence");
    project.write(
        "external/Support/Support.mmt",
        "\nexport { Value }\ndef Value = 7;\n",
    );
    project.write(
        "App/project.marmot",
        "[project]\nname = \"App\"\nsource_dir = \"src\"\n",
    );
    project.write(
        "App/src/Support/Support.mmt",
        "\nexport { Value }\ndef Value = fn() -> Int => 41;\n",
    );
    project.write(
        "App/src/Main/Main.mmt",
        "\nimport { Support }\ndef main = fn() -> Int => Support::Value();\n",
    );

    let report = check_json(
        &compiler,
        &project,
        "App/src/Main/Main.mmt",
        &project.path("external"),
    );
    assert_eq!(report["success"], false, "{report}");
    assert_eq!(report["report"]["errors"][0]["code"], "ModuleImportResolutionFailed");
    assert_eq!(
        report["report"]["errors"][0]["message"],
        "Import 'Support' matches more than one module directory."
    );

    // A project.marmot beside a package.marmot wins over it.
    std::fs::remove_file(project.path("external/Support/Support.mmt")).unwrap();
    project.write("App/package.marmot", "[project]\nsource_dir = \"pkgsrc\"\n");
    project.write(
        "App/pkgsrc/Support/Support.mmt",
        "\nexport { Value }\ndef Value = 5;\n",
    );
    let report = check_json(
        &compiler,
        &project,
        "App/src/Main/Main.mmt",
        &project.path("external"),
    );
    assert_eq!(report["report"]["errors"], serde_json::json!([]));
}

#[test]
fn named_project_and_package_roots_resolve_their_declared_modules() {
    let Some(compiler) = compiler() else { return };
    let project = Project::new("module-namespaces");
    project.write(
        "project.marmot",
        "[project]\nentry = \"src/Main\"\nmodule_namespace = \"App\"\nmarmot_path = [\"registry\"]\nregistries = []\n\n[dependencies]\nGreeter = \"^1.0.0\"\n",
    );
    project.write(
        "src/Main/Main.mmt",
        "\nimport { App.Helpers, Greeter.Message, IO }\nIO::PrintLine(App.Helpers::Prefix ++ Greeter.Message::Greeting);\n",
    );
    project.write(
        "src/Helpers/Helpers.mmt",
        "\nexport { Prefix }\ndef Prefix = \"Hello, \";\n",
    );
    project.write(
        "registry/Greeter/package.marmot",
        "[package]\nname = \"Greeter\"\nversion = \"1.0.0\"\nmodule_namespace = \"Greeter\"\n",
    );
    project.write(
        "registry/Greeter/Message/Message.mmt",
        "\nexport { Greeting }\ndef Greeting = \"Marmot!\";\n",
    );
    let output = marmot(&compiler, &project.0, &["run"]);
    assert!(output.status.success(), "{}", text(&output.stderr));
    assert_eq!(text(&output.stdout), "Hello, Marmot!\n");
}

#[test]
fn a_package_manifest_with_a_project_table_is_a_project() {
    let Some(compiler) = compiler() else { return };
    let project = Project::new("fallback");
    project.write(
        "external/Support/Support.mmt",
        "\nexport { Value }\ndef Value = 0;\n",
    );
    project.write(
        "Lib/package.marmot",
        "[project]\nsource_dir = \"libsrc\"\nmodule_namespace = \"Lib\"\n",
    );
    project.write(
        "Lib/libsrc/Support/Support.mmt",
        "\nexport { Value }\ndef Value = fn() -> Int => 99;\n",
    );
    project.write(
        "Lib/libsrc/Main/Main.mmt",
        "\nimport { Lib.Support }\ndef main = fn() -> Int => Lib.Support::Value();\n",
    );

    let report = check_json(
        &compiler,
        &project,
        "Lib/libsrc/Main/Main.mmt",
        &project.path("external"),
    );
    assert_eq!(report["report"]["errors"], serde_json::json!([]));
    assert_eq!(report["report"]["warnings"], serde_json::json!([]));
}

#[test]
fn init_scaffolds_projects_and_packages() {
    let Some(compiler) = compiler() else { return };
    let project = Project::new("init");

    let created = marmot(
        &compiler,
        &project.0,
        &["init", "CliProject", "--name", "CliProject"],
    );
    assert!(text(&succeeded(&created).stdout).starts_with("Initialized Marmot project at "));
    assert_eq!(
        project.read("CliProject/project.marmot"),
        "[project]\nname = \"CliProject\"\nentry = \"src/Main\"\nsource_dir = \"src\"\npackages_dir = \"packages\"\nprelude_dir = \"MarmotPrelude\"\n\n[test]\ndir = \"test\"\ntimeout_ms = 30000\n"
    );
    assert_eq!(
        project.read("CliProject/src/Main/Main.mmt"),
        "import { IO }\n\nIO::PrintLine(\"Hello from CliProject\")\n"
    );
    assert!(
        project.path("CliProject/packages").is_dir() && project.path("CliProject/test").is_dir()
    );
    assert_eq!(project.read("CliProject/.gitignore"), "/target/\n");
    succeeded(&marmot(&compiler, &project.path("CliProject"), &["run"]));
    assert!(project.path("CliProject/target/src/Main.mmc").exists());

    let again = marmot(&compiler, &project.0, &["init", "CliProject"]);
    assert!(!again.status.success());
    assert!(text(&again.stderr).contains("project.marmot already exists"));

    let package = marmot(
        &compiler,
        &project.0,
        &[
            "init",
            "--package",
            "CliPackage",
            "--name",
            "123-demo",
            "--format",
            "json",
        ],
    );
    let payload: serde_json::Value = serde_json::from_slice(&succeeded(&package).stdout).unwrap();
    assert_eq!(payload["success"], serde_json::Value::Bool(true));
    assert_eq!(payload["kind"], "package");
    let manifest = project.read("CliPackage/package.marmot");
    assert!(
        manifest.contains("module_namespace = \"Package123_demo\""),
        "{manifest}"
    );
    assert!(
        manifest.contains("exports = [\"Package123_demo\"]"),
        "{manifest}"
    );
    assert!(project.path("CliPackage/Package123_demo.mmt").exists());
}

#[test]
fn test_runs_the_projects_tests_with_its_packages() {
    let Some(compiler) = compiler() else { return };
    let project = greeter_project("test");
    project.write(
        "project.marmot",
        "[project]\nentry = \"src/Main\"\nmarmot_path = [\"registry\"]\n\n[dependencies]\nGreeter = \"^1.0.0\"\n\n[test]\ndir = \"checks\"\ntimeout_ms = 2000\n",
    );
    project.write(
        "checks/greets/greets.mmt",
        "\nimport { Greeter }\ndef main = fn() -> Int => 0;\ndef greeting = Greeter::Hello(\"test\");\n",
    );
    project.write(
        "checks/hangs/hangs.mmt",
        "\ndef Spin = fn(n: Int) -> Int => Spin(n + 1);\nSpin(0);\n",
    );

    let tested = marmot(&compiler, &project.0, &["test", "--format", "json"]);
    assert!(!tested.status.success());
    let payload: serde_json::Value = serde_json::from_slice(&tested.stdout)
        .unwrap_or_else(|_| panic!("{}{}", text(&tested.stdout), text(&tested.stderr)));
    assert_eq!(payload["summary"]["total"], 2, "{payload}");
    assert_eq!(payload["summary"]["passed"], 1, "{payload}");
    assert_eq!(payload["summary"]["timedOut"], 1, "{payload}");

    let one = marmot(&compiler, &project.0, &["test", "--test", "greets/greets.mmt"]);
    succeeded(&one);
}

#[test]
fn fmt_is_the_compilers() {
    let Some(compiler) = compiler() else { return };
    let project = Project::new("fmt");
    project.write("Main/Main.mmt", "\ndef   main = fn() -> Int => 0;\n");

    let checked = marmot(&compiler, &project.0, &["fmt", "Main/Main.mmt", "--check"]);
    let direct = marmotc(&compiler, &project.0, &["fmt", "Main/Main.mmt", "--check"]);
    assert_eq!(checked.status.code(), direct.status.code());
    assert!(!checked.status.success());

    succeeded(&marmot(&compiler, &project.0, &["fmt", "Main/Main.mmt", "-w"]));
    succeeded(&marmot(&compiler, &project.0, &["fmt", "Main/Main.mmt", "--check"]));
}

#[test]
fn fmt_without_a_path_formats_the_project_but_not_other_peoples_code() {
    let Some(compiler) = compiler() else { return };
    let project = greeter_project("fmt-project");
    succeeded(&marmot(&compiler, &project.0, &["install"]));
    let messy = "\ndef   main = fn() -> Int => 0;\n";
    project.write("src/Main/Main.mmt", messy);
    project.write("test/Smoke/Smoke.mmt", messy);
    project.write(".hidden/Skip.mmt", messy);
    project.write("registry/Punctuation/Extra/Extra.mmt", messy);
    project.write("MarmotPrelude/Extra/Extra.mmt", messy);
    let installed = project.read("packages/Greeter-1.2.0/Greeter/Greeter.mmt");
    project.write(
        "packages/Greeter-1.2.0/Greeter/Greeter.mmt",
        &(installed.clone() + "def   x = 1;\n"),
    );

    let checked = marmot(&compiler, &project.0, &["fmt", "--check"]);
    assert!(!checked.status.success());
    assert_eq!(
        project.read("src/Main/Main.mmt"),
        messy,
        "--check must not write"
    );

    succeeded(&marmot(&compiler, &project.path("src"), &["fmt"]));
    assert_ne!(project.read("src/Main/Main.mmt"), messy);
    assert_ne!(project.read("test/Smoke/Smoke.mmt"), messy);
    assert_eq!(project.read(".hidden/Skip.mmt"), messy);
    assert_eq!(project.read("MarmotPrelude/Extra/Extra.mmt"), messy);
    assert_eq!(project.read("registry/Punctuation/Extra/Extra.mmt"), messy);
    assert_eq!(
        project.read("packages/Greeter-1.2.0/Greeter/Greeter.mmt"),
        installed + "def   x = 1;\n"
    );
    succeeded(&marmot(&compiler, &project.0, &["fmt", "--check"]));
}

#[test]
fn fmt_uses_symmetrical_parentheses_for_large_calls() {
    let Some(compiler) = compiler() else { return };
    let project = Project::new("fmt-large-calls");
    project.write(
        "Main/Main.mmt",
        concat!(
            "\n",
            "def Apply=fn(f:fn(Int)->Int,value:Int)->Int=>f(value);\n",
            "def result=Apply(fn(value:Int)->Int=>{def doubled=value*2;doubled+1},2);\n",
            "def small=Apply(fn(value:Int)->Int=>value+1,2);\n",
        ),
    );
    succeeded(&marmot(&compiler, &project.0, &["fmt", "Main/Main.mmt", "-w"]));
    let formatted = project.read("Main/Main.mmt");
    assert!(formatted.contains("def result = Apply\n(\n    fn(value: Int) -> Int => {\n"));
    assert!(formatted.contains("    },\n    2\n);\n"));
    assert!(formatted.contains("def small = Apply(fn(value: Int) -> Int => value + 1, 2);"));
    succeeded(&marmot(
        &compiler,
        &project.0,
        &["fmt", "Main/Main.mmt", "--check"],
    ));
    succeeded(&marmot(&compiler, &project.0, &["check", "Main/Main.mmt"]));
}

#[test]
fn run_in_json_reports_the_builds_warnings_and_the_runs_errors() {
    let Some(compiler) = compiler() else { return };
    let project = Project::new("run-json");
    project.write(
        "Main/Main.mmt",
        "\nimport { IO }\ndef main = fn() -> Int => {\n    def unused = 1;\n    0\n};\nIO::PrintLine(\"before\");\ndef xs = [1];\nIO::PrintLine((xs[3]) as Text);\n",
    );

    let ran = marmot(
        &compiler,
        &project.0,
        &["run", "Main/Main.mmt", "--format", "json"],
    );
    assert!(!ran.status.success());
    let payload: serde_json::Value = serde_json::from_slice(&ran.stdout)
        .unwrap_or_else(|_| panic!("{}{}", text(&ran.stdout), text(&ran.stderr)));
    assert_eq!(payload["command"], "run");
    assert_eq!(payload["success"], false);
    assert_eq!(payload["stdout"], "before\n");
    assert_eq!(payload["report"]["warnings"][0]["code"], "UnusedLocal");
    assert_eq!(payload["report"]["errors"][0]["code"], "IndexOutOfBounds");
    // Outside a project the program is built somewhere temporary.
    assert!(!project.path("target").exists());
    assert!(!project.path("Main.mmc").exists());

    project.write("Broken/Broken.mmt", "\ndef broken = ;\n");
    let broken = marmot(
        &compiler,
        &project.0,
        &["run", "Broken/Broken.mmt", "--format", "json"],
    );
    let payload: serde_json::Value = serde_json::from_slice(&broken.stdout).unwrap();
    assert_eq!(payload["command"], "run");
    assert_eq!(payload["report"]["errors"][0]["stage"], "Parser");
}

#[test]
fn run_hands_the_vm_a_packages_native_library() {
    let Some(compiler) = compiler() else { return };
    // The test library the compiler's build makes beside it.
    let library = if cfg!(windows) {
        compiler.with_file_name("marmot_test_native.dll")
    } else if cfg!(target_os = "macos") {
        compiler.with_file_name("libmarmot_test_native.dylib")
    } else {
        compiler.with_file_name("libmarmot_test_native.so")
    };
    if !library.is_file() {
        eprintln!("skipped: no test library at {}", library.display());
        return;
    }

    let project = Project::new("run-native");
    project.write(
        "project.marmot",
        "[project]\nentry = \"src/Main\"\nmarmot_path = [\"registry\"]\n\n[dependencies]\nNative = \"^1.0.0\"\n",
    );
    project.write(
        "src/Main/Main.mmt",
        "\nimport { IO, Native }\nIO::PrintLine((Native::Answer()) as Text);\n",
    );
    // A prebuilt library under a name no search would find: only the tool's
    // --library can hand it over.
    let prebuilt = "path = \"bin/prebuilt.bin\"\n";
    project.write(
        "registry/Native/package.marmot",
        &format!(
            "[package]\nname = \"Native\"\nversion = \"1.0.0\"\n\n[ffi]\nenabled = true\nlibrary_name = \"marmot_test_native\"\n\n[prebuilt.windows_x64]\n{prebuilt}\n[prebuilt.linux_x86_64]\n{prebuilt}\n[prebuilt.macos_arm64]\n{prebuilt}\n[prebuilt.macos_x86_64]\n{prebuilt}"
        ),
    );
    project.write(
        "registry/Native/Native/Native.mmt",
        "\nexport { Answer }\nforeign \"marmot_test_answer\" Answer : fn() -> Int from \"marmot_test_native\";\n",
    );
    std::fs::create_dir_all(project.path("registry/Native/bin")).unwrap();
    std::fs::copy(&library, project.path("registry/Native/bin/prebuilt.bin")).unwrap();

    let ran = marmot(&compiler, &project.0, &["run"]);
    assert_eq!(text(&succeeded(&ran).stdout), "42\n");
}

#[test]
fn test_checks_exit_status_and_snapshots_outside_a_project() {
    let Some(compiler) = compiler() else { return };
    let project = Project::new("test-snapshots");
    let hello = "\nimport { IO }\nIO::PrintLine(\"hello\");\n";
    project.write("test/hello/hello.mmt", hello);
    project.write("test/hello/hello.expected", "hello\n");
    project.write("test/wrong/wrong.mmt", hello);
    project.write("test/wrong/wrong.expected", "goodbye\n");
    // A failure test passes by failing to compile, and its snapshot is the error.
    project.write("test/failure/broken/broken.mmt", "\ndef broken = ;\n");
    project.write(
        "test/warns/warns.mmt",
        "\ndef main = fn() -> Int => {\n    def unused = 1;\n    0\n};\n",
    );
    project.write(
        "test/warns/warns.warnings.json",
        "[{\"code\": \"UnusedLocal\"}]\n",
    );
    project.write(
        "test/doc_examples/skipped/skipped.mmt",
        "\ndef broken = ;\n",
    );

    let tested = marmot(&compiler, &project.0, &["test", "--format", "json"]);
    let payload: serde_json::Value = serde_json::from_slice(&tested.stdout)
        .unwrap_or_else(|_| panic!("{}{}", text(&tested.stdout), text(&tested.stderr)));
    let results: BTreeMap<String, serde_json::Value> = payload["results"]
        .as_array()
        .unwrap()
        .iter()
        .map(|result| (result["name"].as_str().unwrap().to_string(), result.clone()))
        .collect();
    assert_eq!(
        results.keys().cloned().collect::<Vec<_>>(),
        ["failure/broken/broken.mmt", "hello/hello.mmt", "warns/warns.mmt", "wrong/wrong.mmt"],
        "{payload}"
    );
    assert_eq!(results["hello/hello.mmt"]["passed"], true, "{payload}");
    assert_eq!(results["failure/broken/broken.mmt"]["passed"], true, "{payload}");
    assert_eq!(results["failure/broken/broken.mmt"]["expectedToFail"], true);
    assert_eq!(results["wrong/wrong.mmt"]["passed"], false);
    assert!(
        results["wrong/wrong.mmt"]["error"]
            .as_str()
            .unwrap()
            .starts_with("Output snapshot mismatch.")
    );
    // The warning snapshot names only the code; the rest of the warning differs.
    assert_eq!(results["warns/warns.mmt"]["passed"], false, "{payload}");
    assert!(
        results["warns/warns.mmt"]["error"]
            .as_str()
            .unwrap()
            .starts_with("Warning snapshot mismatch.")
    );
    assert!(!tested.status.success());
    // Outside a project the tests are built somewhere temporary.
    assert!(!project.path("target").exists());

    let one = marmot(&compiler, &project.0, &["test", "hello"]);
    let rendered = text(&succeeded(&one).stdout);
    assert!(rendered.contains("Total: 1/1 passed"), "{rendered}");
}

#[test]
fn test_forwards_cooperative_scheduling_to_the_vm() {
    let Some(compiler) = compiler() else { return };
    let project = Project::new("test-cooperative-scheduler");
    project.write(
        "test/failure/deadlock/deadlock.mmt",
        r#"
import { Concurrency }
def channel: Channel<Int> = Concurrency::MakeChannel(1);
Concurrency::Receive(channel);
"#,
    );
    let tested = marmot(
        &compiler,
        &project.0,
        &["test", "--worker-threads", "4", "--format", "json"],
    );
    let payload: serde_json::Value = serde_json::from_slice(&succeeded(&tested).stdout).unwrap();
    let result = &payload["results"][0];
    assert_eq!(result["passed"], true, "{payload}");
    assert!(
        result["output"]
            .as_str()
            .unwrap()
            .contains("No runnable workers or pending operations can wake the suspended program."),
        "{payload}"
    );
}

/// When a file was last written, to see whether a build happened.
fn written_at(path: &Path) -> std::time::SystemTime {
    std::fs::metadata(path).unwrap().modified().unwrap()
}

#[test]
fn run_builds_again_only_when_an_input_changed() {
    let Some(compiler) = compiler() else { return };
    let project = greeter_project("run-cache");
    let program = project.path("target/src/Main.mmc");

    succeeded(&marmot(&compiler, &project.0, &["run"]));
    let first = written_at(&program);
    assert!(project.path("target/src/Main.mmc.stamp").exists());
    assert!(!project.path("target/src/Main.mmc.deps").exists());

    // Nothing changed: the program is not built again, and still runs.
    let again = marmot(&compiler, &project.0, &["run"]);
    assert_eq!(text(&succeeded(&again).stdout), "hello, plan!\n");
    assert_eq!(written_at(&program), first);

    // --rebuild builds anyway.
    succeeded(&marmot(&compiler, &project.0, &["run", "--rebuild"]));
    let rebuilt = written_at(&program);
    assert_ne!(rebuilt, first);

    // A changed entry is a changed input.
    project.write(
        "src/Main/Main.mmt",
        "\n\nimport\n{\n    IO,\n    Greeter,\n}\n\nIO::PrintLine(Greeter::Hello(\"edited\"));\n",
    );
    let edited = marmot(&compiler, &project.0, &["run"]);
    assert_eq!(text(&succeeded(&edited).stdout), "hello, edited!\n");
    let after_entry = written_at(&program);
    assert_ne!(after_entry, rebuilt);

    // So is a changed module in an installed package, which the entry imports.
    project.write(
        "packages/Greeter-1.2.0/Greeter/Greeter.mmt",
        "\nexport { Hello }\n\nimport { Punctuation }\n\ndef Hello = fn(name: Text) -> Text => \"HELLO, \" ++ name ++ Punctuation::Mark();\n",
    );
    let package_edited = marmot(&compiler, &project.0, &["run"]);
    assert_eq!(text(&succeeded(&package_edited).stdout), "HELLO, edited!\n");
    let after_package = written_at(&program);
    assert_ne!(after_package, after_entry);

    project.write("src/Main/Extra.mmt", "def Extra = fn() -> Int => 42\n");
    succeeded(&marmot(&compiler, &project.0, &["run"]));
    assert_ne!(written_at(&program), after_package);
}

#[test]
fn a_skipped_build_still_reports_its_warnings() {
    let Some(compiler) = compiler() else { return };
    let project = Project::new("run-cache-warnings");
    project.write(
        "Main/Main.mmt",
        "\nimport { IO }\ndef main = fn() -> Int => {\n    def unused = 1;\n    0\n};\nIO::PrintLine(\"hi\");\n",
    );
    // Outside a project the program is temporary, so build into a project here.
    project.write("project.marmot", "[project]\nentry = \"Main\"\n");

    let first = marmot(&compiler, &project.0, &["run"]);
    let warning = "Static Analyzer Warning";
    assert!(
        text(&succeeded(&first).stderr).contains(warning),
        "{}",
        text(&first.stderr)
    );

    let again = marmot(&compiler, &project.0, &["run"]);
    assert!(
        text(&succeeded(&again).stderr).contains(warning),
        "{}",
        text(&again.stderr)
    );
    assert_eq!(text(&again.stdout), text(&first.stdout));
    assert_eq!(text(&again.stderr), text(&first.stderr));

    let json = marmot(&compiler, &project.0, &["run", "--format", "json"]);
    let payload: serde_json::Value = serde_json::from_slice(&succeeded(&json).stdout).unwrap();
    assert_eq!(payload["command"], "run");
    assert_eq!(
        payload["report"]["warnings"][0]["code"], "UnusedLocal",
        "{payload}"
    );

    // The json run rebuilt to record its report; a second one replays it.
    let json_again = marmot(&compiler, &project.0, &["run", "--format", "json"]);
    let payload: serde_json::Value =
        serde_json::from_slice(&succeeded(&json_again).stdout).unwrap();
    assert_eq!(
        payload["report"]["warnings"][0]["code"], "UnusedLocal",
        "{payload}"
    );
}

#[test]
fn compiler_job_limits_and_timings_reach_build_check_and_cached_run() {
    let Some(compiler) = compiler() else { return };
    let project = Project::new("compiler-jobs");
    project.write("project.marmot", "[project]\nentry = \"Main\"\n");
    project.write(
        "Main/Main.mmt",
        "\nimport { IO }\nIO::PrintLine(\"hi\");\n",
    );
    succeeded(&marmot(&compiler, &project.0, &["run"]));
    for command in ["build", "check", "run"] {
        let output = marmot(
            &compiler,
            &project.0,
            &[command, "--jobs", "1", "--timings", "--format", "json"],
        );
        let payload: serde_json::Value =
            serde_json::from_slice(&succeeded(&output).stdout).unwrap();
        assert_eq!(payload["success"], true);
        assert!(text(&output.stderr).contains("Workers: 1 configured, 1 peak active"));
        if command == "run" {
            assert_eq!(payload["stdout"], "hi\n");
        }
    }

    project.write(
        "test/hello/hello.mmt",
        "\nimport { IO }\nIO::PrintLine(\"hi\");\n",
    );
    project.write("test/hello/hello.expected", "hi\n");
    for jobs in ["1", "4"] {
        let output = marmot(
            &compiler,
            &project.0,
            &["test", "--jobs", jobs, "--format", "json"],
        );
        let payload: serde_json::Value =
            serde_json::from_slice(&succeeded(&output).stdout).unwrap();
        assert_eq!(payload["summary"]["passed"], 1);
        assert_eq!(
            payload["results"][0]["output"]
                .as_str()
                .unwrap()
                .replace("\r\n", "\n"),
            "hi\n"
        );
    }
}
