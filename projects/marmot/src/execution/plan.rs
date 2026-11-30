use crate::paths::{self, DirectoryList};
use crate::project::manifest::{self, PACKAGE_MANIFEST};
use crate::project::packages::{self, Mode};
use crate::project::version::Version;
use serde::Serialize;
use std::collections::BTreeMap;
use std::path::{Path, PathBuf};
use std::process::Command;
use std::time::SystemTime;

pub(crate) const PLAN_VERSION: u32 = 1;

/// The JSON document `marmotc --plan` reads.
#[derive(Debug, Serialize, PartialEq, Eq)]
pub(crate) struct Plan {
    pub(crate) version: u32,
    /// Absent in the plan for `marmot test`, whose tests are each compiled
    /// with the plan's inputs and their own entry.
    #[serde(skip_serializing_if = "Option::is_none")]
    pub(crate) entry: Option<String>,
    pub(crate) search_paths: Vec<String>,
    #[serde(skip_serializing_if = "BTreeMap::is_empty")]
    pub(crate) module_roots: BTreeMap<String, String>,
    pub(crate) native_libraries: Vec<PlanNativeLibrary>,
}

/// How a library that source names with `from "name"` may be used, which the
/// compiler records in the program, and where the tool found its file.
#[derive(Debug, Serialize, PartialEq, Eq)]
pub(crate) struct PlanNativeLibrary {
    pub(crate) name: String,
    /// Not part of the plan: where a file is belongs to the run, which the tool
    /// passes to marmotvm.
    #[serde(skip)]
    pub(crate) path: String,
    pub(crate) thread_safe: bool,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub(crate) checksum: Option<String>,
}

impl Plan {
    pub(crate) fn to_json(&self) -> String {
        serde_json::to_string_pretty(self).expect("a plan always serialises") + "\n"
    }

    pub(crate) fn add_stdlib(&mut self, vm: &Path, compiler: &Path) -> Result<(), String> {
        if self
            .native_libraries
            .iter()
            .any(|library| library.name == "marmotstdlib")
        {
            return Err("'marmotstdlib' is reserved for the toolchain's standard library".into());
        }
        if let Some(path) = super::toolchain::find_stdlib(vm, compiler) {
            self.native_libraries.push(PlanNativeLibrary {
                name: "marmotstdlib".into(),
                path: paths::display(&paths::absolute(&path)),
                thread_safe: true,
                checksum: None,
            });
        }
        Ok(())
    }
}

/// The native libraries of the packages a program compiled from these
/// directories can reach: the entry's own package and any package that is
/// itself a search path.
fn native_libraries(
    entry_directory: &Path,
    search_paths: &[PathBuf],
    compiler: &Version,
    warnings: &mut Vec<String>,
) -> Result<Vec<PlanNativeLibrary>, String> {
    let mut libraries: Vec<PlanNativeLibrary> = Vec::new();
    let mut providers: Vec<String> = Vec::new();
    let mut seen_roots: Vec<String> = Vec::new();
    for directory in
        std::iter::once(entry_directory).chain(search_paths.iter().map(PathBuf::as_path))
    {
        let key = paths::identity_key(directory);
        if seen_roots.contains(&key) || !directory.join(PACKAGE_MANIFEST).exists() {
            continue;
        }
        seen_roots.push(key);

        // A manifest that does not load provides no library; say why.
        let package = match manifest::read_package(directory, compiler) {
            Ok(package) => package,
            Err(error) => {
                warnings.push(format!(
                    "{}: {error}",
                    paths::display(&directory.join(PACKAGE_MANIFEST))
                ));
                continue;
            }
        };
        let Some(native) = package.native else {
            continue;
        };
        if let Some(index) = libraries
            .iter()
            .position(|existing| existing.name == native.name)
        {
            return Err(format!(
                "two packages provide the native library '{}': {} and {}",
                native.name,
                providers[index],
                paths::display(directory)
            ));
        }

        if let Some(command) = native
            .build
            .as_deref()
            .filter(|_| needs_build(directory, &native.library))
        {
            build_native_library(directory, &native, command)?;
        }

        providers.push(paths::display(directory));
        libraries.push(PlanNativeLibrary {
            name: native.name,
            path: paths::display(&native.library),
            thread_safe: native.thread_safe,
            checksum: native.checksum,
        });
    }

    Ok(libraries)
}

/// A library is built when it is missing or a file in its package changed
/// after it was.
fn needs_build(directory: &Path, library: &Path) -> bool {
    std::fs::metadata(library)
        .and_then(|metadata| metadata.modified())
        .map_or(true, |built| changed_since(directory, built))
}

fn changed_since(directory: &Path, time: SystemTime) -> bool {
    std::fs::read_dir(directory)
        .into_iter()
        .flatten()
        .flatten()
        .any(|entry| match entry.file_type() {
            Ok(kind) if kind.is_dir() => changed_since(&entry.path(), time),
            _ => entry
                .metadata()
                .and_then(|metadata| metadata.modified())
                .is_ok_and(|modified| modified > time),
        })
}

/// Runs a package's `[build].command` in its directory. The command writes
/// the library to the path in `MARMOT_LIBRARY_OUTPUT`.
fn build_native_library(
    directory: &Path,
    native: &manifest::NativeLibrary,
    command: &str,
) -> Result<(), String> {
    eprintln!(
        "Building native library '{}' in {}",
        native.name,
        paths::display(directory)
    );
    if let Some(parent) = native.library.parent() {
        std::fs::create_dir_all(parent)
            .map_err(|error| format!("cannot create {}: {error}", paths::display(parent)))?;
    }
    let output = shell(command)
        .current_dir(directory)
        .env("MARMOT_LIBRARY_OUTPUT", &native.library)
        .output()
        .map_err(|error| format!("cannot run [build].command for '{}': {error}", native.name))?;
    if !output.status.success() {
        return Err(format!(
            "building native library '{}' failed ({}):\n{}{}",
            native.name,
            output.status,
            String::from_utf8_lossy(&output.stdout),
            String::from_utf8_lossy(&output.stderr)
        ));
    }
    if !native.library.exists() {
        return Err(format!(
            "[build].command for '{}' succeeded but did not write {}",
            native.name,
            paths::display(&native.library)
        ));
    }
    // Files the build wrote after the library, such as a build log, would
    // otherwise be newer than it and build it again on every run.
    std::fs::File::options()
        .write(true)
        .open(&native.library)
        .and_then(|library| library.set_modified(SystemTime::now()))
        .map_err(|error| format!("cannot touch {}: {error}", paths::display(&native.library)))
}

#[cfg(windows)]
fn shell(command: &str) -> Command {
    use std::os::windows::process::CommandExt;
    let mut shell = Command::new("cmd");
    shell.arg("/C").raw_arg(command);
    shell
}

#[cfg(not(windows))]
fn shell(command: &str) -> Command {
    let mut shell = Command::new("sh");
    shell.arg("-c").arg(command);
    shell
}

/// Search paths for sources under `directory`, and any warnings about the
/// project's packages. Inside a project this resolves and installs packages
/// when the lockfile is missing or out of date.
struct SourceInputs {
    search_paths: Vec<PathBuf>,
    module_roots: BTreeMap<String, PathBuf>,
    warnings: Vec<String>,
}

fn inputs(
    directory: &Path,
    environment: &[PathBuf],
    compiler: &Version,
    mode: Mode,
) -> Result<SourceInputs, String> {
    match manifest::find_workspace(directory)? {
        Some(workspace) => {
            let prepared = packages::prepare(&workspace, mode, environment, compiler)?;
            let mut module_roots = BTreeMap::new();
            let workspace_root = workspace.root.join(&workspace.source_dir);
            let sources = std::iter::once((workspace.module_namespace.as_ref(), &workspace_root))
                .chain(prepared.graph.packages.values().map(|package| {
                    (package.manifest.module_namespace.as_ref(), &package.manifest.directory)
                }));
            for (namespace, directory) in sources {
                if let Some(namespace) = namespace
                    && let Some(previous) = module_roots.insert(namespace.clone(), directory.clone())
                {
                    return Err(format!(
                        "Module namespace '{namespace}' is assigned to both {} and {}.",
                        previous.display(), directory.display(),
                    ));
                }
            }
            Ok(SourceInputs {
                search_paths: prepared.search_paths,
                module_roots,
                warnings: prepared.warnings,
            })
        }
        None => {
            let mut directories = DirectoryList::default();
            directories.push(directory.to_path_buf());
            for path in environment {
                directories.push(path.clone());
            }
            Ok(SourceInputs {
                search_paths: directories.into_vec(),
                module_roots: BTreeMap::new(),
                warnings: Vec::new(),
            })
        }
    }
}

fn assemble(
    entry: Option<&Path>,
    directory: &Path,
    sources: &mut SourceInputs,
    compiler: &Version,
    mode: Mode,
) -> Result<Plan, String> {
    Ok(Plan {
        version: PLAN_VERSION,
        entry: entry.map(paths::display),
        native_libraries: if mode == Mode::ReadOnly {
            Vec::new()
        } else {
            native_libraries(directory, &sources.search_paths, compiler, &mut sources.warnings)?
        },
        search_paths: sources.search_paths
            .iter()
            .filter(|path| !sources.module_roots.values().any(|root| root == *path))
            .map(|path| paths::display(path))
            .collect(),
        module_roots: sources.module_roots.iter()
            .map(|(name, path)| (name.clone(), paths::display(path)))
            .collect(),
    })
}

/// The plan for compiling `entry`, and any warnings about its project's packages.
pub(crate) fn make_plan(
    entry: &Path,
    environment: &[PathBuf],
    compiler: &Version,
) -> Result<(Plan, Vec<String>), String> {
    entry_plan(entry, environment, compiler, Mode::PreferLockfile)
}

pub(crate) fn analysis_plan(
    entry: &Path,
    environment: &[PathBuf],
    compiler: &Version,
) -> Result<(Plan, Vec<String>), String> {
    entry_plan(entry, environment, compiler, Mode::ReadOnly)
}

fn entry_plan(
    entry: &Path,
    environment: &[PathBuf],
    compiler: &Version,
    mode: Mode,
) -> Result<(Plan, Vec<String>), String> {
    let entry = paths::absolute(entry);
    let entry_directory = if entry.is_dir() {
        entry.as_path()
    } else if entry.is_file() {
        entry.parent().expect("an absolute file has a parent")
    } else {
        return Err(format!("no such module directory or source file: {}", entry.display()));
    };
    let mut sources = inputs(&entry_directory, environment, compiler, mode)?;
    if manifest::find_workspace(entry_directory)?.is_none() {
        sources.search_paths.retain(|path| path != entry_directory);
        if let Some(parent) = entry_directory.parent() {
            if !sources.search_paths.iter().any(|path| path == parent) {
                sources.search_paths.insert(0, parent.to_owned());
            }
        }
    }
    let plan_entry = if mode == Mode::ReadOnly { &entry } else { entry_directory };
    let plan = assemble(
        Some(plan_entry),
        entry_directory,
        &mut sources,
        compiler,
        mode,
    )?;
    Ok((plan, sources.warnings))
}

/// A plan with no entry, for compiling every file under `directory` (tests).
pub(crate) fn inputs_plan(
    directory: &Path,
    environment: &[PathBuf],
    compiler: &Version,
) -> Result<(Plan, Vec<String>), String> {
    let directory = paths::absolute(directory);
    let mut sources = inputs(&directory, environment, compiler, Mode::PreferLockfile)?;
    let plan = assemble(
        None,
        &directory,
        &mut sources,
        compiler,
        Mode::PreferLockfile,
    )?;
    Ok((plan, sources.warnings))
}

#[cfg(test)]
mod tests;
