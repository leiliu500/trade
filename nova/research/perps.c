#include "research.h"

typedef struct {
  int hours;
  double annual, coverage, k, mm, leverage, stop, size_cap, lot, drag, crowd, basis;
} Policy;

static const Policy rules[] = {
  [BTC] = {24, .50, 1.25, 3, .01, 2, .04, 1, .0001, .30, .05, 1},
  [ETH] = {18, .80, 1.50, 4.5, .015, 1.5, .05, .75, .001, .20, .04, .75},
  [SOL] = {.hours=6, .mm=.025, .leverage=2, .stop=.06, .lot=.01, .drag=.10}
};
static const double fraction = .0009; /* planned capital loss per entry */

double r_headroom(int side, double entry, double stop, double boundary) {
  double x = side * (entry - stop), l = side * (entry - boundary);
  return 0 < x && x < l ? l / x : 0;
}

static double liquidation(const RPosition *p, const Policy *rule) {
  double balance = p->margin + p->funding - p->fees;
  return p->fill + p->side * (p->fill * rule->mm - balance / p->qty);
}

static bool valid(const RPerp *q) {
  double fields[] = {q->mark, q->index, q->oi, q->bid, q->ask, q->bs, q->as, q->sigma};
  for (size_t j = 0; j < sizeof(fields)/sizeof(*fields); ++j)
    if (!isfinite(fields[j]) || fields[j] <= 0 || fields[j] > 1e15) return false;
  if (q->ask < q->bid || q->at < R_WINDOW * R_HOUR) return false;
  uint64_t hour = q->at / R_HOUR * R_HOUR;
  for (int i = 0; i < R_WINDOW; ++i) {
    RRate r = q->rates[i];
    if (r.at != hour - (R_WINDOW - 1 - i) * R_HOUR ||
        !isfinite(r.rate) || fabs(r.rate) > R_CAP + 1e-12 || !isfinite(r.usd) ||
        fabs(r.usd) > 1e9 || (r.rate == 0) != (r.usd == 0) || r.rate * r.usd < 0)
      return false;
  }
  return true;
}

/* Each venue rate is effective from the stated UTC hour. Prorate the absolute
   USD per coin rate, even for the first and last incomplete hours. */
static void accrue(RPosition *p, const RPerp *q) {
  for (int i = 0; i < R_WINDOW; ++i) {
    RRate r = q->rates[i];
    uint64_t from = p->accrued > r.at ? p->accrued : r.at;
    uint64_t to = q->at < r.at + R_HOUR ? q->at : r.at + R_HOUR;
    if (from >= to) continue;
    p->funding -= p->side * r.usd * p->qty * ((double)(to - from) / R_HOUR);
    if (to == r.at + R_HOUR) {
      p->receive = r.rate * p->side < 0 ? p->receive + 1 : 0;
      p->pay = r.rate * p->side > 0 ? p->pay + 1 : 0;
    }
  }
  p->accrued = q->at;
}

static double record_interest(RBook *b, const RPerp *q) {
  double prior = 0;
  unsigned n = 0;
  for (unsigned i = 0; i < b->interest_count; ++i) {
    RInterest prev = b->interest[i];
    uint64_t age = q->at - prev.at;
    if (age > R_HOUR + 120000) continue;
    if (age >= R_HOUR) prior = prev.oi;
    b->interest[n++] = prev;
  }
  if (!n || q->at - b->interest[n-1].at >= 25000)
    b->interest[n++] = (RInterest){q->at, q->oi};
  b->interest_count = n;
  return prior;
}

static bool extreme(RBook *b, const RPerp *q, int side, double *rank, double *worst) {
  int count = 0, capped = 0;
  double now = -side * q->rates[R_WINDOW-1].rate;
  for (int i = 0; i < R_WINDOW; ++i) {
    double favorable = -side * q->rates[i].rate;
    count += favorable <= now;
    capped = fabs(favorable - R_CAP) <= 1e-12 ? capped + 1 : 0;
    *worst = fmax(*worst, -favorable);
  }
  *rank = (double)count / R_WINDOW;
  r_metric(b, "FEQ", *rank);
  if (b->asset == SOL) r_metric(b, "at_cap", capped);
  return now > 0 && (*rank >= .975 || capped >= 2);
}

static const char *ether(RBook *b, const RPerp *q, int side, double stop, bool *reduce) {
  double rate = q->rates[R_WINDOW-1].rate, basis = q->mark / q->index - 1;
  bool alarm = basis * rate < 0 && fabs(basis) >= .002 && fabs(rate) >= .0001;
  b->alarm = alarm ? b->alarm + 1 : 0;
  r_flag(b, "MFD", alarm);
  if (b->alarm >= 2) return "Persistent mark and funding disagreement";
  json_object *levels = n_member(q->risk, "shelves"), *upgrade = n_member(q->risk, "upgrade");
  uint64_t ts = n_timestamp(n_member(q->risk, "at"));
  if (!ts || ts > q->at || q->at - ts > 300000 ||
      !json_object_is_type(upgrade, json_type_boolean) ||
      !json_object_is_type(levels, json_type_array))
    return "Awaiting ETH liquidation levels and upgrade status";
  if (json_object_get_boolean(upgrade)) return "Protocol upgrade exclusion";
  double opposite = q->mark * (1 + side * rules[ETH].stop);
  double adverse = 0, other = 0;
  for (size_t i = 0; i < json_object_array_length(levels); ++i) {
    json_object *row = json_object_array_get_idx(levels, i);
    double price = r_number(row, "price"), usd = r_number(row, "usd");
    if (!(price > 0 && usd > 0)) return "Invalid liquidation levels";
    if (price > fmin(stop, q->mark) && price <= fmax(stop, q->mark)) adverse += usd;
    if (price > fmin(opposite, q->mark) && price <= fmax(opposite, q->mark)) other += usd;
  }
  double lse = adverse / (q->oi * q->mark);
  r_metric(b, "LSE", lse);
  r_metric(b, "LSE_other", other / (q->oi * q->mark));
  *reduce = lse >= .02;
  return lse >= .05 ? "Adverse liquidation shelf" : NULL;
}

static double coverage(double income, double fee) {
  return fee > 0 ? income / fee : (income > 0 ? INFINITY : 0);
}

static const char *entry_gate(RBook *b, const RCosts *c, const RPerp *q, const Policy *rule,
                              double prior, double favor, double rank, double worst, bool feg) {
  double fee = 2 * c->fee, income = favor * rule->hours;
  r_metric(b, "FCR", coverage(income, fee));
  if (b->asset == SOL) {
    double glb = 1 - pow(1 - fraction, 10);
    r_metric(b, "GLB", glb);
    r_flag(b, "FEG", feg);
    if (glb > .10) return "Geometric loss budget exceeded";
    return feg ? NULL : "Funding below extreme rank";
  }
  const RRate *v = q->rates + R_WINDOW - 3;
  bool rising = fabs(v[0].rate) <= fabs(v[1].rate) && fabs(v[1].rate) <= fabs(v[2].rate);
  bool veto = prior > 0 && q->oi / prior - 1 >= rule->crowd &&
              fabs(favor * 8760) >= rule->annual && rising;
  if (prior > 0) {
    r_metric(b, "oi_change", q->oi / prior - 1);
    r_flag(b, "OICV", veto);
  }
  if (b->asset == ETH) {
    income = (.80 * favor - .20 * worst) * rule->hours;
    r_metric(b, "NFC", coverage(income, fee));
    if (rank < .90) return "Funding rank below 90%";
  }
  if (!prior) return "Collecting one hour of open interest";
  if (veto) return "Open interest crowding veto";
  if (favor * 8760 < rule->annual || income <= 0 || income < rule->coverage * fee)
    return "Funding below threshold or fee hurdle";
  return NULL;
}

static void enter(RBook *b, const RCosts *c, const RPerp *q, const Policy *rule, int side,
                  double stop, double worst, bool reduced) {
  uint64_t hour = q->at / R_HOUR;
  double fill = (side > 0 ? q->ask : q->bid) * (1 + side * c->slip);
  double equity = c->capital + b->results.net;
  double drag = rule->hours * fmax(R_CAP, worst) * 1.10;
  double unit = fabs(fill - stop) + fill * (drag + 2.1 * c->fee);
  double qty = equity * fraction / unit;
  if (b->asset != SOL) qty = fmin(qty, c->crypto_size * rule->size_cap / fill);
  qty = floor(qty * (reduced ? .5 : 1.) / rule->lot) * rule->lot;
  if (qty <= 0 || qty > (side > 0 ? q->as : q->bs))
    { r_wait(b, "Insufficient size or depth"); return; }
  RPosition p = {.at=q->at, .side=side, .entry=q->mark, .fill=fill, .index=q->index,
                 .stop=stop, .margin=qty*fill/rule->leverage, .fees=qty*fill*c->fee,
                 .accrued=q->at, .size=qty, .qty=qty, .reduced=reduced, .hour=hour};
  double l = liquidation(&p, rule), distance = side * (q->mark - l);
  double fdbf = drag * qty * fill / p.margin;
  r_metric(b, "FDBF", fdbf);
  r_metric(b, "planned_loss", qty * unit);
  r_metric(b, "margin", p.margin);
  r_metric(b, "liquidation", l);
  if (p.margin > equity || side * (fill - stop) <= 0 || distance <= fabs(q->mark - stop) ||
      fdbf > rule->drag) { r_wait(b, "Margin, exit geometry or funding budget"); return; }
  if (b->asset == SOL) {
    double lhm = r_headroom(side, q->mark, stop, l);
    r_metric(b, "LHM", lhm);
    if (lhm < 2) { r_wait(b, "Insufficient liquidation headroom"); return; }
  } else {
    double ldvu = distance / (q->mark * q->sigma);
    r_metric(b, "LDVU", ldvu);
    if (ldvu < rule->k) { r_wait(b, "Insufficient volatility distance"); return; }
  }
  if (!b->pending_ms || b->pending_side != side || b->pending_hour != hour) {
    r_wait(b, "Awaiting a new confirming quote");
    b->pending_ms = q->at;
    b->pending_side = side;
    b->pending_hour = hour;
    return;
  }
  snprintf(p.instrument, sizeof(p.instrument), "%s %s perpetual",
           side > 0 ? "Long" : "Short", r_asset[b->asset]);
  b->pos = p;
  b->pending_ms = 0;
}

static void reduce(RBook *b, const RCosts *c, const RPerp *q, double fill, bool liquidation_hit) {
  RPosition *p = &b->pos;
  double lot = rules[b->asset].lot;
  double take = p->partial && !liquidation_hit ? floor(p->qty / (2 * lot)) * lot : p->qty;
  if (take <= 0) take = p->qty;
  if (!liquidation_hit && take > (p->side > 0 ? q->bs : q->as))
    { r_wait(b, "Exit waiting for displayed depth"); return; }
  double weight = take / p->qty;
  double fees = weight * p->fees + fill * take * c->fee;
  double funding = p->funding * weight;
  double gross = p->side * (fill - p->fill) * take;
  double writeoff = -weight * p->margin - (gross + funding - fees);
  p->realized.gross += gross;
  p->realized.fees += fees;
  p->realized.funding += funding;
  p->realized.adjustment += liquidation_hit ? writeoff : fmax(0, writeoff);
  if (take == p->qty) {
    r_close(b, c, liquidation_hit ? "Liquidation · isolated margin lost" : p->exit, p->realized);
    b->next_entry = (b->at / R_HOUR + 1) * R_HOUR;
  } else {
    p->qty -= take;
    p->margin *= 1 - weight;
    p->fees *= 1 - weight;
    p->funding *= 1 - weight;
    p->reduced = true;
    r_wait(b, p->exit);
    p->exit[0] = 0;
    p->partial = false;
  }
}

bool r_perp(RBook *b, const RCosts *c, const RPerp *q) {
  RPosition *p = &b->pos;
  if (b->asset < BTC || b->asset > SOL || !valid(q) ||
      (p->at && p->accrued < q->rates[0].at) || !r_observe(b, q->at)) return false;
  const Policy *rule = &rules[b->asset];
  double rate = q->rates[R_WINDOW-1].rate, prior = record_interest(b, q);
  int side = p->at ? p->side : (rate > 0 ? -1 : 1);
  double basis = q->mark / q->index - 1, stop = p->at ? p->stop : q->mark * (1 - side * rule->stop);
  double worst = 0, rank, favor = -side * rate;
  bool feg = extreme(b, q, side, &rank, &worst), shelf_reduce = false;
  r_metric(b, "hourly_rate", rate);
  r_metric(b, "annual", favor * 8760);
  r_metric(b, "basis", basis);
  r_metric(b, "sigma", q->sigma);
  const char *gate = entry_gate(b, c, q, rule, prior, favor, rank, worst, feg);
  const char *protect = NULL;
  if (b->asset == ETH) protect = ether(b, q, side, stop, &shelf_reduce);
  if (b->asset == SOL && !q->network_ok) protect = "Network or SOL funding status unavailable or degraded";
  if (!p->at) {
    if (b->halted) r_wait(b, "Drawdown halt · review required");
    else if (q->at < b->next_entry) r_wait(b, "Waiting for next funding hour");
    else if (protect || gate) r_wait(b, protect ? protect : gate);
    else enter(b, c, q, rule, side, stop, worst, shelf_reduce);
    if (!p->at) return true;
  }
  accrue(p, q);
  double l = liquidation(p, rule), distance = side * (q->mark - l);
  double px = (side > 0 ? q->bid : q->ask) * (1 - side * c->slip);
  if (distance <= 0) {
    reduce(b, c, q, px, true);
    return true;
  }
  double net = side * (px - p->fill) * p->qty - p->fees - px * p->qty * c->fee + p->funding;
  RStats done = p->realized;
  r_mark(b, c, done.gross + done.funding - done.fees + done.adjustment + fmax(-p->margin, net));
  r_metric(b, "liquidation", l);
  r_metric(b, "FSS receiving", p->receive);
  r_metric(b, "FSS paying", p->pay);
  r_metric(b, "margin", p->margin);
  r_metric(b, "accrued_funding", p->funding);
  const char *reason = side * (q->mark - stop) <= 0 ? "Mark stop" : protect;
  if (b->halted) reason = "Drawdown halt · review required";
  if (!reason && (q->at - p->at >= rule->hours * R_HOUR || q->mark > 1.10 * p->entry))
    reason = "Holding or notional limit";
  const char *partial = NULL;
  if (b->asset == SOL) {
    if (p->hour != q->at / R_HOUR) {
      p->normal = feg ? 0 : p->normal + 1;
      p->hour = q->at / R_HOUR;
    }
    double lhm = r_headroom(side, p->entry, stop, l);
    double pdf = fmax(0, side * (p->entry - q->mark)) / fabs(p->entry - stop);
    r_metric(b, "LHM", lhm);
    r_metric(b, "PDF", pdf);
    if (!reason && (lhm < 2 || p->normal >= 2)) reason = "Headroom or funding normalization";
    if (pdf >= .75) partial = "75% of price risk used · reduced";
  } else {
    /* M1-M0 = (I1-I0)(1+b0) + I1(b1-b0). */
    double adverse = fmax(0, -side * q->index * (basis - (p->entry / p->index - 1)) * p->qty);
    double ldvu = distance / (q->mark * q->sigma);
    r_metric(b, "LDVU", ldvu);
    r_metric(b, "MBDF", p->funding > 0 ? adverse / p->funding : INFINITY);
    if (!reason && (p->pay >= 2 || ldvu < rule->k)) reason = "Paying streak or liquidation distance";
    if (!reason && q->at > p->at && (p->funding <= 0 || adverse > rule->basis * p->funding))
      reason = "Basis drag exceeded funding budget";
    if (shelf_reduce) partial = "Adverse shelf reduction";
  }
  if (p->exit[0]) {
    if (reason && p->partial) {
      snprintf(p->exit, sizeof(p->exit), "%s", reason);
      p->partial = false;
    }
    reduce(b, c, q, px, false);
  } else if (reason || (partial && !p->reduced)) {
    p->partial = !reason;
    snprintf(p->exit, sizeof(p->exit), "%s", reason ? reason : partial);
    snprintf(b->reason, sizeof(b->reason), "Exit pending · %s", reason ? reason : partial);
  } else r_wait(b, "Monitoring open perpetual");
  return true;
}
