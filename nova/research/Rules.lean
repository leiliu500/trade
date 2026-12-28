import Std

/- NOVA research, Lean 4.24, no external libraries.
   Prices and quantities here are exact rationals, or integer ticks for payoffs.
   These claims concern the model. Fills, jumps, rate persistence, and empirical
   profitability are outside it. No floating-point implementation refinement. -/
namespace Nova

-- Positive-denominator ratios (OS-1/2/3/4, OQ-3/4, PB-1/2/4, PE-1/2, PS-1/3/4).
theorem ratio (n d t : Rat) (pos : 0 < d) : n/d ≥ t ↔ n ≥ t*d := by
  have h : n/d*d = n := Rat.div_mul_cancel (by grind)
  constructor
  · intro a
    have := Rat.mul_le_mul_of_nonneg_right a (show 0 ≤ d by grind)
    grind
  · intro a
    by_cases b : n/d < t
    · have := Rat.mul_lt_mul_of_pos_right b pos
      grind
    · grind

theorem ceiling (n d t : Rat) (pos : 0 < d) : n/d ≤ t ↔ n ≤ t*d := by
  have h : n/d*d = n := Rat.div_mul_cancel (by grind)
  constructor
  · intro a
    have := Rat.mul_le_mul_of_nonneg_right a (show 0 ≤ d by grind)
    grind
  · intro a
    by_cases b : t < n/d
    · have := Rat.mul_lt_mul_of_pos_right b pos
      grind
    · grind

-- P-S1, P-Q5. Put spread loss before credit. Reflect the price axis for calls.
def put (wing strike x : Int) := max (strike-x) 0 - max (wing-x) 0
def call (strike wing x : Int) := put (-wing) (-strike) (-x)
def liability (a b c d x : Int) := put a b x + call c d x

theorem spread (a b x r : Int) (order : a < b) (credit : 0 < r ∧ r < b-a) :
    -(b-a-r) ≤ r-put a b x ∧ r-put a b x ≤ r ∧
    (x ≤ a → r-put a b x = -(b-a-r)) ∧ (x ≥ b → r-put a b x = r) ∧
    (r-put a b x = 0 ↔ x = b-r) := by
  unfold put
  omega

theorem condor (a b c d x r : Int) (order : a < b ∧ b < c ∧ c < d)
    (credit : 0 < r ∧ r < min (b-a) (d-c)) :
    -(max (b-a) (d-c)-r) ≤ r-liability a b c d x ∧ r-liability a b c d x ≤ r ∧
    liability a b c d a = b-a ∧ liability a b c d d = d-c ∧
    liability a b c d b = 0 ∧ (r-liability a b c d x = 0 ↔ x = b-r ∨ x = c+r) := by
  unfold liability call put
  omega

-- P-S2. Per-position loss bounds need not be attained simultaneously.
theorem bookBound (xs : List (Int × Int)) (h : ∀ p ∈ xs, p.1 ≤ p.2) :
    (xs.map Prod.fst).sum ≤ (xs.map Prod.snd).sum := by
  induction xs with
  | nil => simp
  | cons p ps ih =>
    simp at h ⊢
    have := ih (fun ⟨a,b⟩ => h.2 a b)
    omega

-- P-S3, P-S5, P-S7, P-S8, P-Q3.
theorem tver (theta vega t : Rat) (hv : vega < 0) :
    theta / (-vega) ≥ t ↔ theta + vega ≥ (t-1)*(-vega) := by
  rw [ratio _ _ _ (by grind)]
  grind

theorem cwf (credit width cap : Rat) (hw : 0 < width) :
    credit / width ≥ cap ↔ width-credit ≤ (1-cap)*width := by
  rw [ratio _ _ _ hw]
  grind

theorem capture (credit debit : Rat) (hc : 0 < credit) :
    (credit-debit)/credit ≥ 1/2 ↔ debit ≤ credit/2 := by
  rw [ratio _ _ _ hc]
  have twice : (credit/2)*2 = credit := Rat.div_mul_cancel (by decide)
  have same : (1:Rat)/2*credit = credit/2 := by
    rw [Rat.div_def, Rat.div_def, Rat.one_mul, Rat.mul_comm]
  rw [same]
  grind

theorem pcfBounds (r v w : Rat) (hr : 0 < r) (h : 0 ≤ v ∧ v ≤ w) :
    (r-v)/r ≤ 1 ∧ (r-v)/r ≥ (-(w-r))/r := by
  rw [ceiling _ _ _ hr, ratio _ _ _ hr, Rat.div_mul_cancel (by grind)]
  grind

theorem skew (p c atm : Rat) :
    (p-atm)-(c-atm) ≤ 0 ↔ c ≥ p := by grind

theorem parallelDifference (p atm shift : Rat) :
    (p+shift)-(atm+shift) = p-atm := by grind

-- P-S4, P-Q1. Each row is a quantity-weighted Greek for a contract.
theorem bucketSum (xs : List (Nat × Int)) (k : Nat) :
    (xs.map Prod.snd).sum =
    ((xs.filter (fun p => p.1 == k)).map Prod.snd).sum +
    ((xs.filter (fun p => p.1 != k)).map Prod.snd).sum := by
  induction xs with
  | nil => simp
  | cons p ps ih =>
    by_cases h : p.1 = k <;> simp [h] <;> omega

-- P-S6/P-Q2. Only conditional on the two-component total-variance model.
theorem eventVariance (total base move e : Rat) (model : total = base + move*move)
    (hm : 0 ≤ move) (he : 0 ≤ e) :
    total-base = move*move ∧ (move ≥ e ↔ total-base ≥ e*e) := by
  have id : total-base = move*move := by grind
  rw [id]
  constructor
  · rfl
  constructor
  · intro a
    have := Rat.mul_le_mul_of_nonneg_right a he
    have := Rat.mul_le_mul_of_nonneg_left a hm
    grind
  · intro a
    by_cases b : move < e
    · have := Rat.mul_lt_mul_of_pos_right b (show 0 < e by grind)
      have := Rat.mul_le_mul_of_nonneg_left (show move ≤ e by grind) hm
      grind
    · grind

-- P-Q4 scenario uses only the two aggregates. It is not a jump bound.
def shock (v g h move : Rat) := -(v*h + g*move*move/2)
theorem shockCap (v g h move equity cap : Rat) (he : 0 < equity) :
    shock v g h move / equity ≤ cap ↔ shock v g h move ≤ cap*equity :=
  ceiling _ _ _ he

-- P-Q6 rule premise requires the flagged exit to have executed.
theorem exclusion (admitted flagged exited : Prop) (exitRule : admitted → flagged → exited)
    (held : admitted ∧ ¬exited) : ¬flagged := fun hf => held.2 (exitRule held.1 hf)

-- P-B1/P-L4: arbitrary signed funding payments in integer money units.
theorem dragBound (payments : List Int) (cap : Int) (bound : ∀ p ∈ payments, p ≤ cap) :
    payments.sum ≤ (payments.length : Int)*cap := by
  induction payments with
  | nil => simp
  | cons p ps ih =>
    simp at bound ⊢
    have := ih bound.2
    rw [Int.add_mul, Int.one_mul]
    omega

-- P-B2/P-L6. Work per coin. Paid fees and funding decrease balance.
def boundary (side entry mm balance : Rat) := entry + side*(entry*mm-balance)
theorem marginChange (side e mm balance payment : Rat) :
    boundary side e mm (balance-payment) = boundary side e mm balance + side*payment := by
  unfold boundary
  grind

theorem ldvu (distance sigma mark k : Rat) (hs : 0 < sigma) (hm : 0 < mark) :
    distance/(sigma*mark) ≥ k ↔ distance ≥ k*(sigma*mark) :=
  ratio _ _ _ (Rat.mul_pos hs hm)

-- P-B3, P-L2. Newest interval first. True denotes paying, receiving or at-cap.
def streak : List Bool → Nat
  | [] => 0
  | b :: rest => if b then 1 + streak rest else 0

theorem streakLength (xs : List Bool) (n : Nat) :
    n ≤ streak xs ↔ n ≤ xs.length ∧ (xs.take n).all id = true := by
  induction n generalizing xs with
  | zero => simp
  | succ n ih =>
    cases xs with
    | nil => simp [streak]
    | cons b bs =>
      cases b <;> simp [streak, Nat.add_comm 1, ih]

-- P-B4. Decompose mark P&L into index and basis, before fees/funding.
theorem basis (i j b c : Rat) :
    j*(1+c)-i*(1+b) = (j-i)*(1+b)+j*(c-b) := by grind

-- P-B6. Applies only to the stipulated no-recourse paper rule. No ADL/venue failure.
theorem isolated (posted net : Int) : -posted ≤ max (-posted) net := by omega

-- P-E2. Half-open intervals avoid double-counting a price at a shared endpoint.
def shelf (a b : Int) (levels : List (Int × Int)) :=
  (levels.map (fun p => if a < p.1 ∧ p.1 ≤ b then p.2 else 0)).sum

theorem adjacent (a b c : Int) (levels : List (Int × Int)) (h : a ≤ b ∧ b ≤ c) :
    shelf a b levels + shelf b c levels = shelf a c levels := by
  induction levels with
  | nil => simp [shelf]
  | cons p ps ih =>
    unfold shelf at *
    simp only [List.map_cons, List.sum_cons]
    split <;> split <;> split <;> omega

-- P-E3. Rank uses inclusive ties on the favorable scale.
theorem rank (x : Int) (xs : List Int) :
    (xs.filter (· ≤ x)).length ≤ xs.length ∧
    ((xs.filter (· ≤ x)).length = xs.length ↔ ∀ y ∈ xs, y ≤ x) := by
  induction xs with
  | nil => simp
  | cons y ys ih =>
    by_cases h : y ≤ x <;> simp [h] <;> omega

-- P-L1. In adverse-distance coordinates, ordering alone assumes no fills.
theorem headroom (stop liquidation : Rat) (pos : 0 < stop) :
    liquidation/stop > 1 ↔ stop < liquidation := by
  have := ceiling liquidation stop 1 pos
  grind

-- P-L3. Loss is assumed to equal f each step. Real gaps can exceed it.
theorem geometric (c : Nat → Rat) (f : Rat) (loss : ∀ n, c (n+1) = c n * (1-f))
    (n : Nat) : c n = c 0 * (1-f)^n := by
  induction n with
  | zero => simp
  | succ n ih => rw [loss, ih, Rat.pow_succ, Rat.mul_assoc]

theorem glb (f tolerance : Rat) (n : Nat) :
    1-(1-f)^n ≤ tolerance ↔ (1-f)^n ≥ 1-tolerance := by
  generalize (1-f)^n = r
  grind

-- P-L5. Price trigger conditional on positive quantity and trigger distance.
theorem pdf (adverse stop : Rat) (pos : 0 < stop) :
    adverse/stop ≥ 1 ↔ adverse ≥ stop := by
  rw [ratio _ _ _ pos]
  grind

-- Additional exact gates. Denote volatilities and premiums in consistent units.
theorem sprFlat (putIV atm : Rat) (h : 0 < atm) :
    putIV/atm = 1 ↔ putIV = atm := by
  have a := ratio putIV atm 1 h
  have b := ceiling putIV atm 1 h
  grind

theorem inversion (front back bound : Rat) :
    front-back > bound ↔ front > back+bound := by grind

theorem pcfDecreasing (r x y : Rat) (hr : 0 < r) (h : x < y) :
    (r-y)/r < (r-x)/r := by
  have a := ratio (r-y) r ((r-x)/r) hr
  rw [Rat.div_mul_cancel (by grind)] at a
  grind

-- Being just under a cap is admissible. If the next copy fails, so do all
-- larger counts (in integer exposure units with a nonnegative load).
theorem binding (q load cap : Nat) (bad : cap < (q+1)*load) (n : Nat) (hn : q < n) :
    cap < n * load := by
  exact Nat.lt_of_lt_of_le bad (Nat.mul_le_mul_right load hn)

-- Zero fees require a strictly positive numerator. No infinity in the field.
def covered (income fee hurdle : Rat) : Prop :=
  if fee = 0 then 0 < income else income/fee ≥ hurdle

theorem coverage (income fee hurdle : Rat) (h : 0 ≤ fee) :
    covered income fee hurdle ↔
      (fee = 0 ∧ 0 < income) ∨ (0 < fee ∧ income ≥ hurdle*fee) := by
  unfold covered
  by_cases hf : fee = 0
  · simp [hf]
  · have hp : 0 < fee := by grind
    simp [hf, hp, ratio _ _ _ hp]

theorem netFunding (f g psi horizon fee hurdle : Rat) (h : 0 < fee) :
    (f*horizon*(1-psi) - g*horizon*psi)/fee ≥ hurdle ↔
    f*horizon*(1-psi) - g*horizon*psi ≥ hurdle*fee :=
  ratio _ fee hurdle h

-- Each payment is a rate times the corresponding interval notional.
theorem signedFunding (side : Int) (rows : List (Int × Int)) :
    (rows.map (fun p => -side*p.1*p.2)).sum =
      -side * (rows.map (fun p => p.1*p.2)).sum := by
  induction rows with
  | nil => simp
  | cons p ps ih =>
    simp only [List.map_cons, List.sum_cons, ih]
    rw [Int.mul_add, Int.mul_assoc]

theorem monotoneMargin (s e mm balance debit : Rat)
    (hs : s = 1 ∨ s = -1) (hd : 0 ≤ debit) :
    0 ≤ s * (boundary s e mm (balance-debit) - boundary s e mm balance) := by
  rw [marginChange]
  rcases hs with h | h <;> subst s <;> grind

theorem zeroDistance (distance vol : Rat) (hv : 0 < vol) :
    distance/vol = 0 ↔ distance = 0 := by
  have a := ratio distance vol 0 hv
  have b := ceiling distance vol 0 hv
  grind

-- A geometric property of the plan, conditional on executing at the trigger.
theorem planned (q entry stop drag fee cap : Rat) :
    q*(entry-stop)+drag+fee ≤ cap ↔ q*(entry-stop) ≤ cap-drag-fee := by grind

-- The input has been converted to exact fixed-point ticks before comparison.
def crowding (change limit rate threshold : Int) (recent : List Bool) : Bool :=
  decide (change ≥ limit) && decide (rate ≥ threshold) && recent.all id
theorem veto (change limit rate threshold : Int) (recent : List Bool) :
    crowding change limit rate threshold recent ↔
    change ≥ limit ∧ rate ≥ threshold ∧ recent.all id = true := by
  simp [crowding, and_assoc]

def alarm (basis rate beta phi : Int) : Bool :=
  decide ((basis ≥ beta ∧ rate ≤ -phi) ∨ (basis ≤ -beta ∧ rate ≥ phi))
theorem divergence (basis rate beta phi : Int) (hb : beta > 0) (hp : phi > 0) :
    alarm basis rate beta phi = true →
    (basis > 0 ∧ rate < 0) ∨ (basis < 0 ∧ rate > 0) := by
  simp only [alarm, decide_eq_true_eq]
  omega

theorem shelfMonotone (a b c : Int) (xs : List (Int × Int)) (h : a ≤ b ∧ b ≤ c)
    (nonnegative : ∀ p ∈ xs, 0 ≤ p.2) : shelf a b xs ≤ shelf a c xs := by
  induction xs with
  | nil => simp [shelf]
  | cons p ps ih =>
    have step := ih (fun t ht => nonnegative t (List.mem_cons_of_mem _ ht))
    have hp := nonnegative p (by simp)
    unfold shelf at *
    simp only [List.map_cons, List.sum_cons]
    split <;> split <;> omega

theorem fundingGate (rank target : Rat) (atCap : List Bool) (n : Nat) :
    (rank ≥ target ∨ n ≤ streak atCap) ↔
    (rank ≥ target ∨ (n ≤ atCap.length ∧ (atCap.take n).all id = true)) := by
  rw [streakLength]

-- P-L1: interval crossing supplied as an explicit intermediate value property.
-- No claim that a sampled mark path or an executable exit has this property.
theorem crossing (path : Rat → Rat) (stop liq t : Rat) (_ht : 0 < t)
    (start : path 0 = 0) (finish : path t = liq) (hs : 0 < stop)
    (ahead : liq/stop > 1)
    (intermediate : ∀ x, path 0 < x → x < path t → ∃ u, 0 < u ∧ u < t ∧ path u = x) :
    ∃ u, 0 < u ∧ u < t ∧ path u = stop := by
  have h := (headroom stop liq hs).mp ahead
  exact intermediate stop (by grind) (by grind)

theorem positiveCapital (c : Nat → Rat) (f : Rat) (small : f < 1)
    (init : 0 < c 0) (loss : ∀ n, c (n+1) = c n * (1-f)) (n : Nat) : 0 < c n := by
  induction n with
  | zero => exact init
  | succ n ih =>
    rw [loss]
    exact Rat.mul_pos ih (by grind)

end Nova
