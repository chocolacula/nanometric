rule("mode.fuzz")
    on_load(function (target)
        if not is_mode("fuzz") then
            return
        end

        local toolchain = tostring(get_config("toolchain"))
        if toolchain ~= "llvm" and toolchain ~= "clang" then
            raise("fuzz mode needs libFuzzer, install propper toolchain and configure")
        end

        target:add("cxflags", "-fsanitize=fuzzer-no-link",
                   "-fno-omit-frame-pointer", {force = true})
        target:set("symbols", "debug")
        target:set("optimize", "fast")
    end)

rule("fuzz")
  on_load(function (target)
    if not target:name():endswith("_fuzz") then
      return
    end

    if not is_mode("fuzz") then
      target:set("enabled", false)
      return
    end

    target:set("kind", "binary")
    target:set("group", "fuzz")
    target:add("cxflags", "-fno-sanitize-recover=all", {force = true})
    target:add("ldflags", "-fsanitize=fuzzer", {force = true})
  end)

task("fuzz")
    set_menu {
        usage = "xmake fuzz [options] [targets]",
        options = {
            {"s", "seconds", "kv", "600", "time budget per target"},
            {nil, "targets", "vs", nil, "fuzz target names, defaults to every fuzz target"}
        }
    }
    on_run(function ()
        import("core.base.option")
        import("core.project.config")
        import("core.project.project")

        -- Loading the project reruns every rule, and those read the config.
        config.load()

        -- The fuzz rule puts every target it claims in one group, so an
        -- unnamed run is the whole group.
        local function selected()
            local names = option.get("targets")
            if names then
                return table.imap(names, function (_, name)
                    return assert(project.target(name), "no such target: " .. name)
                end)
            end

            local targets = {}
            for _, t in pairs(project.targets()) do
                if t:get("group") == "fuzz" and t:is_enabled() then
                    table.insert(targets, t)
                end
            end
            assert(#targets > 0, "no fuzz targets, configure with `xmake preset fuzz`")

            -- Fuzz runs are long and target order varies between runs, so sort
            -- to run the targets in the same order every time.
            table.sort(targets, function (a, b) return a:name() < b:name() end)
            return targets
        end

        -- Build targets before the run
        local targets = selected()
        os.execv("xmake", table.join({ "build" }, table.imap(targets, function (_, t)
            return t:name()
        end)))

        for _, t in ipairs(targets) do
            local corpus = path.join(t:scriptdir(), "corpus", t:name())
            os.mkdir(corpus)
            os.execv(t:targetfile(), {
                "-max_total_time=" .. option.get("seconds"),
                "-fork=" .. os.cpuinfo("ncpu"),
                "-merge=1",
                -- "-artifact_prefix=" .. t:scriptdir() .. "/crashes/",
                corpus
            })
        end
    end)
