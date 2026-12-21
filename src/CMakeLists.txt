# 共享基础
add_subdirectory(core)
# 单席玩家数据
add_subdirectory(player)
# 双向对局协议
add_subdirectory(protocol)
# 权威决斗引擎
add_subdirectory(engine)
# 对局服务与房间
add_subdirectory(service)
# 服务端网络适配
add_subdirectory(network)
# 服务端可执行程序
add_subdirectory(server)
# 单席客户端
add_subdirectory(client)
# 单席本机宿主
add_subdirectory(client-host)
# 客户端-渲染端
add_subdirectory(render)
