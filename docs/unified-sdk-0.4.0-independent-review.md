# NRForge ASN1 SDK 0.4.0 候选包独立评审

**结论：PASS**，没有阻断性缺陷。发布前必须先处理问题 1（提交未推送）。

| 项目 | 值 |
|---|---|
| 评审日期 | 2026-12-03 |
| 评审者 | Claude Opus 5.5（Claude Code，独立会话） |
| 评审范围 | `origin/vlm_master` (`9c31f793`)`..1cfa0ace422bb77506e20ee6a17fcf38fe2808f2` |
| 候选包 | `/home/jie/asn1-04/release` |
| 生产证据 | `/home/jie/asn1-04/candidate`、`/home/jie/asn1-04/resources` |
| `candidate.json` SHA256 | `663c92c725070f6b4a3668207616a37c7a1b8b4a7d648df3b3af4e7f647e6e0e` |
| `producer.json` SHA256 | `cd59e11c3c4b0b8af33e31f93941f1d911dd5249be73b0a67254e44c13d5d492` |

结论只对上述 SHA256 的候选包有效。本文不是 Owner 验收，也不是发布授权。
被评审的两个提交带有 Claude Opus 5.5 的共同作者署名，与评审者是同一模型；
评审在单独会话中进行，Owner 可据此判断独立性是否足够。

评审没有改动源码、候选包和证据目录，没有发布，也没有重跑完整生产。
补充测试都在临时目录中进行，脚本和向量没有存入仓库。

## 核对结果

### 1. 哈希：一致

- `candidate.json` 列出的 5 个资产全部匹配；两处 `producer.json` 相同。
- tar 包内 1174 个文件与 `producer.json` 的 `sdk_files` 逐个一致，没有多余文件或链接。
- wheel、wheel 内的 RECORD 和 10 份报告的哈希都匹配。
- 5 个组件的 identity 与 SDK 内的 provenance 一致。
- 生产用的源码快照与 `1cfa0ace` 一致（比对了 `tools`、`python`、`cmake` 和各 `lib*` 代码目录）。

### 2. 阶段与报告：通过

39 个阶段的状态全部是 `EXIT 0`，资源守护正常退出，`oom_kill` 为 0。

| 检查 | 结果 |
|---|---|
| NGAP 安装后消费者 | 30/30 |
| RRC 安装后消费者 | 92/92 |
| wheel 外层消息 | 131 条，通过 |
| wheel Transfer 绑定 | 151 个用例，通过 |
| 外层消息槽 | F1AP 158、E1AP 72、XnAP 89，通过 |
| XnAP oracle | 89 种消息、1002 条向量，通过 |
| 五协议共存链接 | 通过 |

### 3. 两个提交：正确

- `dd552e0a`：新增 XnAP、NG-RAN 切换容器、RRC `HandoverCommand` 和相应的生成器能力。
- `1cfa0ace`：独立根消费者也接受名称不以 `Transfer` 结尾的根。

审阅了生成器、打包和验证脚本的改动，没有发现错误。39 个阶段不包含 `make check`，
因此在隔离副本中补跑：`libasn1typed` 54/54，`libngap` 4/4，
`tools/unified-sdk` 和 `tools/ngap-transfer-sdk` 的 Python 单测全部通过。

### 4. XnAP 来源：TS 38.423 V18.9.0，没有混入其他内容

- 来源 PDF 为 ETSI TS 138 423 V18.9.0 (2026-07)，SHA256
  `ec21598cd5197a268094506d000b33b257b1f51cda7a3eee533acd0a4b7cb2ed`。
- 从 PDF 重新提取 6 个模块，去掉空白和页眉页脚后，与冻结的 schema 逐字符相同。
- 仓库（评审时的提交）、SDK 头文件、provenance 和 schema 中都没有 38.223 的引用。

### 5. 0.3.0 已有类型：没有意外变化

对照对象是本机已安装的 0.3.0 SDK，以及 SHA256 为 `f9ac87b4…e831` 的 0.3.0 wheel。

- 没有删除文件；NGAP、F1AP、E1AP、RRC 已有的类型头文件逐字节相同。
- 967 个旧文件中有 28 个不同：24 个是版本、指纹、清单、一行注释和 RRC 根列表，4 个是 `.a` 库。
- NGAP、F1AP、E1AP 库中只有 `sdk_identity` 目标文件不同。
- RRC 原有的 561 个目标文件中，除 `sdk_identity` 外只有指纹符号名不同；新增的只有 `HandoverCommand`。
- wheel 中原有消息和 Transfer 的转换模式没有变化，只新增 4 个根。

### 6. 补充随机测试：通过

用 pycrate 0.7.11 生成向量，由候选包解码再编码，要求逐字节一致。

| 对象 | 用例 | 失败 |
|---|---:|---:|
| XnAP PDU，88 种消息（不含 `PrivateMessage`） | 5280 | 0 |
| XnAP `AreaScopeOfMDT-NR.choice-extension` | 50 | 0 |
| wheel 新增的 4 个 NGAP 根，各 400 条 | 1600 | 0 |

## 问题

以下问题都不影响候选包的 PASS 结论。

1. **发布前必须处理：`1cfa0ace` 还没有推送到 origin。** 评审时远端没有
   `feature/sdk-0.4.0` 分支。`release.py publish` 要用这个提交打标签，提交不在远端时发布会失败。
2. **wheel 的新切换容器有 4096 字节上限。** 上限写在 `python/ngap_sdk/module.cpp:73-74`，
   调用方无法调高。实测 RRC 容器为 4200 字节时返回 `resource_limit`，
   带完整 UE 能力的切换准备信息可能超过这个大小。C++ 接口没有这个上限。
   建议在发布说明中针对切换容器写明。
3. **自带的 XnAP oracle 没有覆盖新加的 CHOICE 扩展编码。** 它只取根选项。
   V18.9.0 中唯一能构造的此类扩展是 `AreaScopeOfMDT-NR.choice-extension`，本次已补测通过。
   建议以后加入 `tools/xnap-readiness/check_oracle.py`。
4. **恢复脚本仍写死 0.3.0。** 涉及 `tools/unified-sdk` 下的 `resume_ngap.py`、`resume_rrc.py`
   和 `recover_wheel.py`。0.4.0 的生产如果中断，不能用它们续跑。本次一次跑完，不受影响。
5. **两处状态字段容易误读。** `rrc-vectors/cases.json` 的 `PREPARED_NOT_EXECUTED` 只表示准备清单，
   执行结果在 `rrc-installed-execute`。RRC 的 7 个附加根标为 `NOT_RUN` 是有意保守，不代表测试失败。

## 局限

所有验证都是有限用例，不能证明覆盖所有取值，也不能代替与其他厂商 gNB 的互通测试。
