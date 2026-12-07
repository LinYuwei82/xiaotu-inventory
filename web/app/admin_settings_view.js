/* app/admin_settings_view.js：系统参数页静态表单。 */
export function settingPageHtml(writable, showLocalRemember) {
  return `
    <div class="page-head">
      <div>
        <h2>系统参数</h2>
        <p class="page-sub">公司抬头用于打印占位符与默认抬头；其余展示口径当前固定</p>
      </div>
    </div>
    <div class="card">
      <form class="grid-form" data-role="form">
        <label class="field"><span>公司名称</span><input type="text" maxlength="100" data-field="name" ${writable ? "" : "disabled"} /></label>
        <label class="field"><span>联系电话</span><input type="text" maxlength="50" data-field="phone" ${writable ? "" : "disabled"} /></label>
        <label class="field"><span>公司地址</span><input type="text" maxlength="200" data-field="address" ${writable ? "" : "disabled"} /></label>
        <div class="field">
          <span>允许负库存出库</span>
          <label class="inline-check"><input type="checkbox" data-field="allow_negative_stock" ${writable ? "" : "disabled"} /> <span>开启后出库可把结存做成负数</span></label>
          <span class="page-sub" data-role="negative-state"></span>
        </div>
        <label class="field"><span>会话空闲超时（分钟）</span><input type="number" min="1" max="1440" step="1" data-field="session_idle_minutes" ${writable ? "" : "disabled"} /></label>
        <label class="field"><span>会话绝对上限（小时）</span><input type="number" min="1" max="720" step="1" data-field="session_absolute_hours" ${writable ? "" : "disabled"} /></label>
        <label class="field"><span>库存成本口径</span>
          <select data-field="cost_basis" ${writable ? "" : "disabled"}>
            <option value="INCLUSIVE">含税价</option>
            <option value="NET">不含税净额</option>
          </select>
          <span class="page-sub">一般纳税人可切「不含税」；小规模纳税人保持「含税」。切换只影响此后审核的单据，历史结存与毛利不重算。</span>
          <span class="page-sub" data-role="basis-state"></span>
        </label>
        <span class="page-sub">空闲超时按最近访问滑动续期；绝对上限从登录时刻起算，超过后需重新登录。</span>
        <div class="form-actions">
          ${writable ? '<button class="btn primary" type="submit">保存</button>' : '<span class="page-sub">当前角色只读</span>'}
        </div>
      </form>
    </div>
    <div class="card">
      <h3>固定口径（只读）</h3>
      <p class="page-sub">单据编号：前缀 + 日期 YYYYMMDD + 4 位序号，例如 XSCK20261113-0001；前缀按单据类型固定，暂不可改。</p>
      <p class="page-sub">日期显示固定 YYYY-MM-DD；金额为人民币元、2 位小数；数量小数位跟随商品单位设置（0–4 位）。</p>
      <p class="page-sub">打印占位符：{{company_name}}、{{company_phone}}、{{company_address}}；模板抬头为空时默认打印公司名称。</p>
    </div>
    ${
      showLocalRemember
        ? `<div class="card" data-role="local-remember">
      <h3>本机免输</h3>
      <p class="page-sub">钥匙串只保存服务端签发的随机凭据，不保存本机口令；凭据 30 天后失效。</p>
      <label class="inline-check"><input type="radio" name="local-remember" value="on" /> <span>30 天内免输本机口令</span></label>
      <label class="inline-check"><input type="radio" name="local-remember" value="off" /> <span>每次启动都要输入本机口令</span></label>
      <p class="page-sub" data-role="local-remember-state"></p>
      <div class="form-actions">
        <button class="btn" type="button" data-role="local-remember-save">保存本机免输设置</button>
        <button class="btn" type="button" data-role="local-remember-clear">清除本机记忆</button>
      </div>
    </div>`
        : ""
    }`;
}
