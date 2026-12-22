option("bench")
  set_default(true)
  set_showmenu(true)
option_end()

if has_config("bench") then
  add_requires("benchmark v1.9.5")
end

-- Claims every target named `*_bench`, so a benchmark target lists only its files and deps.
rule("bench")
  on_load(function (target)
    if not target:name():endswith("_bench") then
      return
    end

    if not has_config("bench") then
      target:set("enabled", false)
      return
    end

    target:set("kind", "binary")
    target:set("group", "bench")
    target:set("default", false)
    target:add("packages", "benchmark")
  end)
rule_end()
