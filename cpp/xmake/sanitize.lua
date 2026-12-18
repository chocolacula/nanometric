-- Address and thread cannot share a binary, so the sanitizer is a single
-- choice rather than a set of switches.
option("sanitize")
  set_default("none")
  set_showmenu(true)
  set_values("none", "address", "thread")
  set_description("Runtime sanitizer for the instrumented targets")
option_end()

-- A rule rather than flags on the option: the choice has to become a policy per
-- target, and the exclusions live here so that no target has to opt in.
rule("sanitize")
  -- after_load, not on_load: xmake's own c++.build.sanitizer rule reads these
  -- policies from its on_config, and the built-in mode.asan sets them the same way.
  after_load(function (target)
    local kind = get_config("sanitize")
    assert(kind == "none" or kind == "address" or kind == "thread",
      "unknown sanitizer %q, expected none, address or thread", tostring(kind))

    if kind == "none" then
      return
    end

    -- The built-in policies carry the compile and the link flags, and reach
    -- package builds that raw cxflags cannot.
    target:set("policy", "build.sanitizer." .. kind, true)
    -- In -O0 it skips `object-size` check
    target:set("policy", "build.sanitizer.undefined", true)
  end)
rule_end()
