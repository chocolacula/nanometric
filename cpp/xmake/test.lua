option("test")
  set_default(true)
  set_showmenu(true)
option_end()

if has_config("test") then
  add_requires("gtest v1.17.0", {configs = {main = true}})
end

-- Claims every target named `*_test`, so a test target lists only its files and deps.
rule("test")
  on_load(function (target)
    if not target:name():endswith("_test") then
      return
    end

    if not get_config("tests") then
      target:set("enabled", false)
      return
    end

    target:set("kind", "binary")
    target:set("group", "test")
    target:set("default", false)
    target:add("packages", "gtest")
    target:add("tests", "unit")
  end)
rule_end()
