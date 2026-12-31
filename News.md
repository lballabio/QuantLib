Changes for QuantLib 1.45
=========================

SABR calibration now uses Bachelier vega for normal volatilities when vega
weighting is enabled. This can change the fitted parameters and cause swaption
cubes to reject fits that previously passed the error tolerance check.

The following features are deprecated and will be removed in a future release
(probably release 1.50):

- The `JointStochasticProcess` class; for Heston-Hull-White models, see
  `HybridHestonHullWhiteProcess`; otherwise, implement a purpose-built
  `StochasticProcess`.
- The four-argument `detail::SABRSpecs::weight` overload. Direct callers should
  pass a `VolatilityType` before the additional model parameters. If your class
  inherits the four-argument `weight()` from `detail::SABRSpecs` unchanged, specialize
  `detail::WeightTakesVolatilityType` for your class as `std::true_type`.
  Otherwise, calibration still uses lognormal vega for normal quotes.

- The `BachelierCalculator::vanna` method taking only the maturity, which returns
  the sensitivity of vega to the forward; use `vannaForward` for the same result,
  or the overload also taking the spot for the sensitivity to the spot.

Changes for QuantLib 1.44
=========================

Equity total return swaps now support periodic equity payments at a frequency independent of the funding leg; the default remains settlement at maturity.

As announced, it is no longer possible to choose the Boost implementation of `any` and `optional`. Only the `std` implementation can be used.

Features deprecated in release 1.39 were removed in this release; see <https://github.com/lballabio/QuantLib/pull/2659> for a full list.

A number of features were deprecated in this release and will be removed in a future release (probably release 1.49):

- The `ext::any` and `ext::any_cast` aliases; use `std::any` and `std::any_cast`.
- The `ext::optional` and `ext::nullopt` aliases; use `std::optional` and `std::nullopt`.
- The constructor of `MakeCapFloor` taking a strike and/or a forward start; use the other constructor plus the `withStrike` and/or `withForwardStart` methods.
- The constructors of `MakeCms` taking a spread and/or a forward start; use the other constructor plus the `withIborSpread` and/or `withForwardStart` methods.
- The constructors of `MakeOIS` taking a fixed rate and/or a forward start; use the other constructor plus the `withFixedRate` and/or `withForwardStart` methods.
- The constructors of `MakeVanillaSwap` taking a fixed rate and/or a forward start; use the other constructor plus the `withFixedRate` and/or `withForwardStart` methods.
- The constructors of `InverseCumulativeStudent` taking an accuracy and/or a number of iterations, now unused; use the other constructor.
- The unused `nominalTermStructure_` data member of `ZeroCouponInflationSwapHelper`.
- The `Italy::Exchange` element of the `Italy::Market` enumeration; the exchange follows the TARGET calendar.
- The `QL_DEPRECATED` macro; use `[[deprecated("message")]]` and suggest an alternative in the message.

We were still able to test this release with Visual C++ 2017.  Due to limitations of our available CI environments, this might not be the case for future releases.

Finally, in a couple of release we will be changing the default of the` QL_NULL_AS_FUNCTIONS` macro from undefined to defined.


Full list of pull requests
--------------------------

All the pull requests merged in this release are listed on its release page at <https://github.com/lballabio/QuantLib/releases/tag/v1.44>.  The same page also provides the full list of commits since the previous release.
