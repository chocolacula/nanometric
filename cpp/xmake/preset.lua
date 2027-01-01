task("preset")
  set_category("plugin")
  set_menu {
    usage = "xmake preset [name]",
    description = "Configure a named build configuration",
    options = {
      { nil, "name", "v", "dev", "dev, tsan, fuzz or release" },
      { nil, "toolchain", "kv", nil, "override the preset toolchain" },
    },
  }
  on_run(function ()
    import("core.base.option")

    -- Every preset pins every option it names. A value left alone would survive
    -- from whatever was configured before.
    local presets = {
      dev     = { "-m", "debug",    "--sanitize=address", "--coverage=y"},
      tsan    = { "-m", "debug",    "--sanitize=thread",  "--coverage=n"},
      fuzz    = { "-m", "fuzz",     "--sanitize=address", "--coverage=n", "--bench=n"},
      release = { "-m", "release",  "--sanitize=none",    "--coverage=n"},
    }
    local name = option.get("name")
    local args = assert(presets[name], "unknown preset %q", tostring(name))

    local toolchain = option.get("toolchain")
    if toolchain then
      table.insert(args, "--toolchain=" .. toolchain)
    end

    local args = table.join({ "config", "-y" }, args)
    print("xmake %s", table.concat(args, " "))
    local code = os.execv("xmake", args, { try = true })
    if code ~= 0 then
      os.exit(code)
    end
  end)
task_end()
