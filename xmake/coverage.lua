option("coverage")
  set_showmenu(true)
option_end()

rule("coverage")
  -- Note that xmake does not invalidate objects when rule-added cxflags change,
  -- only when a policy does, so toggling this option needs `xmake build -r`.
  -- The counter check in the task below is what catches a tree that was missed.
  on_config(function (target)
    local val = get_config("coverage")
    assert(type(val) == "boolean", "coverage expects boolean, got %q", tostring(val))

    if not val then
      return
    end

    if not target:has_tool("cxx", "clang", "clangxx") then
      raise("coverage needs clang, configure with --toolchain=clang")
    end

    -- Optimized code folds and inlines regions, so counters only map back to
    -- source at -O0. This overrides the mode, coverage is the stronger request.
    target:set("optimize", "none")
    target:set("symbols", "debug")

    -- Coverage data goes to build/coverage, not to default.profraw in the current directory.
    local profile = path.join(os.projectdir(), get_config("builddir") or "build", "coverage",
      "%m.profraw")
    target:add("cxflags", "-fprofile-instr-generate=" .. profile, "-fcoverage-mapping")
    target:add("ldflags", "-fprofile-instr-generate")
    -- The build cache compiles a temporary preprocessed copy, and llvm-cov then
    -- maps every region onto that vanished path instead of the real source.
    -- The built-in mode.coverage rule disables it for the same reason.
    target:set("policy", "build.ccache", false)
  end)

task("coverage")
  set_category("plugin")
  set_menu {
    usage = "xmake coverage [options] [targets]",
    description = "Run the instrumented tests and report line coverage",
    options = {
      { "s", "show",     "k",  nil, "Annotate every source line instead of reporting totals" },
      { "b", "branches", "k",  nil, "Add the region and branch columns" },
      { nil, "targets",  "vs", nil, "Test targets to measure, defaults to all of them" },
    },
  }
  on_run(function()
    import("core.base.option")
    import("core.project.config")
    import("core.project.project")

    -- Apple ships the LLVM tools inside the toolchain, not on PATH.
    local function llvm_tool(name)
      if is_host("macosx") then
        local found = try { function() return os.iorunv("xcrun", { "--find", name }) end }
        if found then
          return found:trim()
        end
      end
      import("lib.detect.find_tool")
      local tool = assert(find_tool(name), "%s not found, install LLVM", name)
      return tool.program
    end

    -- Reconfiguring here would leave the project in whatever state an
    -- interrupted run happened to reach.
    config.load()

    local profdata = llvm_tool("llvm-profdata")
    local cov = llvm_tool("llvm-cov")
    local builddir = config.get("builddir") or "build"
    -- Profiles only, the binaries live in the mode directory beside it.
    local covdir = path.join(os.projectdir(), builddir, "coverage")
    local targets = option.get("targets")

    local function run(program, argv, opts)
      if os.execv(program, argv, table.join(opts or {}, { try = true })) ~= 0 then
        raise("coverage: %s failed", program)
      end
    end

    os.mkdir(covdir)
    -- Stale profiles merge into the report, %m accumulates counts rather than
    -- overwriting them. The instrumented objects stay, only the counters go.
    for _, profile in ipairs(os.files(path.join(covdir, "*.profraw"))) do
      os.rm(profile)
    end

    local buildargs = targets or { "-g", "test" }
    run("xmake", table.join({ "build" }, buildargs))

    -- The exact mode directory, never a `**` walk: the profile directory lives
    -- under the build directory too, and a wildcard would pick up whatever tree
    -- an older layout left behind there.
    local modedir = path.join(os.projectdir(), builddir, config.get("plat"), config.get("arch"),
      config.get("mode"))
    local nm = llvm_tool("llvm-nm")

    -- Test binaries, plus the binaries a target marks with
    -- set_values("coverage.report", true), such as tools the tests run.
    local binaries = os.files(path.join(modedir, "*_test"))
    for _, target in pairs(project.targets()) do
      if target:values("coverage.report") then
        table.insert(binaries, path.absolute(target:targetfile(), os.projectdir()))
      end
    end

    -- Pair every selected binary with -object, or describe the first one
    -- that links without counters.
    local function collect()
      local objects = {}
      for _, binary in ipairs(binaries) do
        if not targets or table.contains(targets, path.basename(binary)) then
          local symbols = try { function() return os.iorunv(nm, { binary }) end } or ""
          if symbols:find("llvm_profile", 1, true) then
            table.insert(objects, "-object")
            table.insert(objects, binary)
          else
            local err = string.format(
              "coverage: %s carries no counters, is the build configured with --coverage=y?",
              path.filename(binary))
            return nil, err
          end
        end
      end
      return objects, nil
    end

    local objects, err = collect()
    -- xmake invalidates objects when a rule changes a policy but not when it
    -- changes cxflags, so the first build after --coverage=y still links the
    -- uninstrumented tree.
    if err then
      run("xmake", table.join({ "build", "-r" }, buildargs))
      objects, err = collect()
      if err then
        raise(err)
      end
    end
    if #objects == 0 then
      raise("coverage: no instrumented binaries found")
    end

    -- %m makes the runtime merge every process into one file per binary
    -- instead of dropping a profile per pid. The pattern expands to a hash
    -- of the binary, so test executables never share a file.
    os.setenv("LLVM_PROFILE_FILE", path.join(covdir, "%m.profraw"))
    run("xmake", table.join({ "test" }, targets and table.imap(targets, function(_, name)
      return name .. "/*"
    end) or {}))
    os.setenv("LLVM_PROFILE_FILE", nil)

    local merged = path.join(covdir, "merged.profdata")
    run(profdata, table.join({ "merge", "-sparse", "-o", merged },
      os.files(path.join(covdir, "*.profraw"))))

    -- Only our own non-test sources are interesting, packages and the test
    -- files themselves are noise.
    local common = table.join({
      "-instr-profile=" .. merged,
      "-ignore-filename-regex=(_test\\.cpp|_bench\\.cpp|/\\.xmake/|/build/|/packages/)",
    }, objects)

    run(cov, table.join({ "export", "-format=lcov" }, common),
      { stdout = path.join(covdir, "lcov.info") })
    -- Absolute paths plus the region and branch columns push the table past
    -- 200 characters, so keep the default report inside a terminal width.
    local view = { "-use-color", "--compilation-dir=." }
    if option.get("show") then
      table.insert(view, 1, "show")
      if option.get("branches") then
        table.insert(view, "-show-branches=count")
      end
    else
      table.insert(view, 1, "report")
      if not option.get("branches") then
        table.insert(view, "--show-region-summary=false")
        table.insert(view, "--show-branch-summary=false")
      end
    end
    run(cov, table.join(view, common))
  end)
