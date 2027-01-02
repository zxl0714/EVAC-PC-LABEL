# 社区服务交接 · 排行榜机体字段

## 部署范围

在线项目目录已独立发布到 [GitHub main](https://github.com/zxl0714/EVAC-PC-LABEL/blob/main/registry/providers.json)。启动器直接读这个文件，社区服务器不用托管目录。向目录添加项目不会创建服务端榜单。

这次需要部署的是五个 PS4 成绩服务共用的 `server/games/ketsui.py`。只改读取榜单的逻辑，无数据库迁移，无需重传录像。不要替换线上 SQLite、配置、启动参数或反向代理。Xbox 360 服务不需要跟着重启。

| 作品 | 服务名（部署前用 systemctl cat 核对） | 端口 |
|---|---|---|
| 绊地狱 | ketsui-live | 18085 |
| 大往生 | cave-daioujou | 18088 |
| ESP Ra.De. | cave-esprade | 18089 |
| 空战之路 | cave-feveron | 18091 |
| Battle Garegga | cave-garegga | 18092 |

## 本地验证

在交接包解压目录或仓库根目录执行。仅访问临时数据库和回环地址。

```sh
PYTHONPATH=tests python3 -B -m unittest tests.ketsui.test_community tests.test_ps4_community_profiles
```

包内 `replay-character.patch` 是相对 EVAC 提交 dd26903 的差异。如现网有定制改动，应在新发行目录对比并合入变更，不能直接覆盖现网代码。关键改动是 Store.page_entries 和 leaderboard 对这一方法的调用。先确认各服务确实从新发行目录导入 server.games.ketsui。

## 上线与回退

1. 记录每个服务的当前发行路径及实际启动命令。按现有备份流程对工作库做 SQLite 一致性快照。记录一条有录像和一条无录像的榜单记录，保留 entry_id、分数、名次和录像摘要用于比对。
2. 在独立目录准备新代码并完成上面的测试。先切换绊地狱服务的发行路径，再运行 `sudo systemctl restart ketsui-live.service`。检查 `systemctl is-active ketsui-live.service` 和 `journalctl -u ketsui-live.service -n 30`。其他四个服务分别按相同流程操作，不要一次性全部切换。
3. 从公开入口只读验证。若第一个榜单没有录像，换用维护者记录的有录像的板号、规则和页码。

```sh
curl -fsS 'https://xiaolu.life/cave/api/v1/games/ketsui/leaderboards?board=0&rules=standard&start=1&count=20' | python3 -m json.tool
```

4. 有可解析录像的 entries 行应出现整数 `replay_character` 和 `replay_stage`，0 也是合法值。绊地狱 0–3 为 A，4–7 为 B。确认相同 entry_id 的分数、名次和摘要未改变，旧客户端仍能读取。无录像或无法解析的条目允许缺省该字段。读取仅检查当前页关联录像的前 4096 字节，解压输出上限为 116 字节。无需下载整场录像。
5. 如果发现异常，将相应服务的发行路径切回原目录，仅重启该服务并复查同一页。保留当前工作库，避免覆盖升级期间的新成绩。

## 新项目

支持 native-v1、ps4-v1 和 xstorage-v1 的客户端可使用目录声明。新榜单仍需服务端按 [HTTP 协议](COMMUNITY_INTEGRATION.md) 配置独立身份、数据校验、榜单规则、录像格式、存储和路由。未匹配的游戏路径应返回 404。先在测试环境验证读榜、提交、重复提交、录像上传下载、损坏数据拒收，再开放生产路由。通用项目可直接在成绩行返回字符串 ship，在榜单定义中提供 mode、ship 和 variant。请勿为不兼容的录像复用已有游戏的榜单。
