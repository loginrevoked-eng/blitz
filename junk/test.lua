local log_debug = logger.core_logger_debug
local log_sui = logger.sui

function test()
    local ports = {22, 80, 443, 8080}
    local tasks = {}

    for _, port in ipairs(ports) do
        tasks[#tasks + 1] = tcp.spawn(coroutine.create(function()
            log_debug("test.lua: connecting to 127.0.0.1:%d", port)

            local sock, err, code = tcp.connect("127.0.0.1", port)
            if not sock then
                log_debug("test.lua: 127.0.0.1:%d connection failed: %s (%s)", port, tostring(err), tostring(code))
                return false
            end

            log_debug("test.lua: connected to 127.0.0.1:%d", port)
            sock:close()
            return true
        end))
    end

    local results = tcp.gather(tasks)
    local completed = 0

    for i, result in ipairs(results) do
        if result.ok then
            completed = completed + 1
            log_debug("test.lua: coroutine %d completed", i)
        else
            log_debug("test.lua: coroutine %d failed: %s", i, tostring(result.error))
        end
    end

    log_sui("test.lua: network and coroutine demo finished (%d/%d coroutines completed)", completed, #tasks)
end
