#include "dal_num_to_string.h"
#include "dal_num_powers.h"
/*
#define		DAL_FRAC_MASK		0x000FFFFFFFFFFFFFU
#define		DAL_EXP_MASK		0x7FF0000000000000U
#define		DAL_HIDDEN_BIT		0x0010000000000000U
#define		DAL_SIGN_MASK		0x8000000000000000U
#define		DAL_EXP_BIAS		(1023 + 52)

#define		dal_abs(n)			((n) < 0 ? -(n) : (n))
#define		dal_min(a, b)		((a) < (b) ? (a) : (b))

static uint64_t tens[] =
{
	10000000000000000000U, 1000000000000000000U, 100000000000000000U,
	10000000000000000U, 1000000000000000U, 100000000000000U,
	10000000000000U, 1000000000000U, 100000000000U,
	10000000000U, 1000000000U, 100000000U,
	10000000U, 1000000U, 100000U,
	10000U, 1000U, 100U,
	10U, 1U
};

static uint64_t	_dal_double_get_bits(double d)
{
	union
	{
		double		dbl;
		uint64_t	i;
	}dbl_bits	= { d };
	return dbl_bits.i;
}

static dalFloat_t _dal_construct_dalFloat(double d)
{
	uint64_t	bits	= _dal_double_get_bits(d);
	dalFloat_t	fp;
	fp.frac				= bits & DAL_FRAC_MASK;
	fp.exp				= (bits & DAL_EXP_MASK) >> 52;

	if (fp.exp)
	{	fp.frac			+= DAL_HIDDEN_BIT;
		fp.exp			-= DAL_EXP_BIAS;
	}else
	{	fp.exp			= -DAL_EXP_BIAS + 1;
	}
	return fp;
}

static void _dal_normalize_dalFloat(dalFloat_t* fp)
{
	while ((fp->frac & DAL_HIDDEN_BIT) == 0)
	{	fp->frac		<<= 1;
		fp->exp--;
	}

	uint32_t	shift	= 64 - 52 - 1;
	fp->frac			<<= shift;
	fp->exp				-= shift;
}

static void _dal_gen_norm_boundaries(dalFloat_t* fp, dalFloat_t* lower, dalFloat_t* upper)
{
	upper->frac			= (fp->frac << 1) + 1;
	upper->exp			= fp->exp - 1;

	while ((upper->frac & (DAL_HIDDEN_BIT << 1)) == 0)
	{	upper->frac <<= 1;
		upper->exp--;
	}

	uint32_t	u_shift	= 64 - 52 - 2;
	upper->frac			<<= u_shift;
	upper->exp			-= u_shift;

	uint32_t	l_shift	= (fp->frac == DAL_HIDDEN_BIT) ? 2 : 1;
	lower->frac			= (fp->frac << l_shift) - 1;
	lower->exp			= fp->exp - l_shift;
	lower->frac			<<= (int64_t)lower->exp - (int64_t)upper->exp;
	lower->exp			= upper->exp;
}

static dalFloat_t _dal_mult_dalFloat(dalFloat_t* a, dalFloat_t* b)
{
	const uint64_t	lomask		= 0x00000000FFFFFFFF;

	uint64_t		ah_bl		= (a->frac >> 32)	* (b->frac & lomask);
	uint64_t		al_bh		= (a->frac & lomask) * (b->frac >> 32);
	uint64_t		al_bl		= (a->frac & lomask) * (b->frac & lomask);
	uint64_t		ah_bh		= (a->frac >> 32)	* (b->frac >> 32);

	uint64_t		tmp			= (ah_bl & lomask) + (al_bh & lomask) + (al_bl >> 32);
	//round up
	tmp							+= 1U << 31;

	dalFloat_t		fp			= {	ah_bh + (ah_bl >> 32) + (al_bh >> 32) + (tmp >> 32),
									a->exp + b->exp + 64 };
	return fp;
}

static void _dal_round_digits(char* digits, uint32_t ndigits, uint64_t delta, uint64_t rem, uint64_t kappa, uint64_t frac)
{
	while (rem < frac && delta - rem >= kappa &&
		   (rem + kappa < frac || frac - rem > rem + kappa - frac))
	{
		digits[ndigits - 1]--;
		rem						+= kappa;
	}
}

static int32_t _dal_generate_digits(dalFloat_t* fp, dalFloat_t* upper, dalFloat_t* lower, char* digits, int32_t* K)
{
	uint64_t	wfrac			= upper->frac - fp->frac;
	uint64_t	delta			= upper->frac - lower->frac;

	dalFloat_t	one;
	one.frac					= 1ULL << -upper->exp;
	one.exp						= upper->exp;

	uint64_t	part1			= upper->frac >> -one.exp;
	uint64_t	part2			= upper->frac & (one.frac - 1);

	uint32_t	idx = 0,	kappa = 10;
	uint64_t*	divp;
	// 1000000000
	for(divp = tens + 10; kappa > 0; divp++)
	{
		uint64_t	div			= *divp;
		uint64_t	digit		= part1 / div;

		if (digit || idx)
		{
			digits[idx++]		= (char)digit + '0';
		}

		part1					-= digit * div;
		kappa--;

		uint64_t	tmp			= (part1 <<-one.exp) + part2;
		if (tmp <= delta)
		{
			*K					+= kappa;
			_dal_round_digits(digits, idx, delta, tmp, div << -one.exp, wfrac);
			return idx;
		}
	}

	// 10
	uint64_t*	unit			= tens + 18;

	while(TRUE)
	{
		part2					*= 10;
		delta					*= 10;
		kappa--;
		uint64_t	digit		= part2 >> -one.exp;

		if (digit || idx)
		{
			digits[idx++]		= (char)digit + '0';
		}

		part2 &= one.frac - 1;

		if (part2 < delta)
		{
			*K					+= kappa;
			_dal_round_digits(digits, idx, delta, part2, one.frac, wfrac * *unit);
			return idx;
		}

		unit--;
	}
}

static uint32_t _dal_grisu2(double d, char* digits, int32_t* K)
{
	dalFloat_t	w				= _dal_construct_dalFloat(d);

	dalFloat_t	lower, upper;
	_dal_gen_norm_boundaries(&w, &lower, &upper);
	_dal_normalize_dalFloat(&w);

	int32_t		k;
	dalFloat_t cp				= _dal_find_pow10(upper.exp, &k);

	w							= _dal_mult_dalFloat(&w, &cp);
	upper						= _dal_mult_dalFloat(&upper, &cp);
	lower						= _dal_mult_dalFloat(&lower, &cp);
	lower.frac++;
	upper.frac--;
	*K							= -k;
	return _dal_generate_digits(&w, &upper, &lower, digits, K);
}

static uint32_t _dal_emit_digits(char* digits, int32_t ndigits, char* dest, int32_t K, bool_t neg)
{
	uint64_t	exp				= dal_abs(K + ndigits - 1);

	//write plain integer
	if (K >= 0 && (exp < (ndigits + 7)))
	{
		uint32_t	result		= ndigits + K;
		while (ndigits > 0)
		{	*dest++				= *digits++;
			ndigits--;
		}
		while (K > 0)
		{	*dest++				= '0';
			K--;
		}
		return result;
	}

	//write decimal w/o scientific notation
	if (K < 0 && (K > -7 || exp < 4))
	{
		int32_t	offset			= ndigits - dal_abs(K);
		//fp < 1.0 -> write leading zero
		if (offset <= 0)
		{
			offset				= -offset;
			*dest++				= '0';
			*dest++				= '.';
			uint32_t	result	= ndigits + 2 + offset;
			while (offset > 0)
			{	*dest++			= '0';
				offset--;
			}
			while (ndigits > 0)
			{	*dest++				= *digits++;
				ndigits--;
			}
			return result;
		}else	//fp > 1.0
		{
			uint32_t	result	= ndigits + 1;
			while (offset > 0)
			{	*dest++			= *digits++;
				offset--;
				ndigits--;
			}
			*dest++				= '.';
			while (ndigits > 0)
			{	*dest++			= *digits++;
				ndigits--;
			}
			return result;
		}
	}//if (K < 0 && (K > -7 || exp < 4))

	//write decimal w/ scientific notation
	int32_t	temp				= (neg == TRUE) ? 17 : 18;
	ndigits						= dal_min(ndigits, temp);
	char*	beg					= dest;
	*dest++						= digits[0];

	if(ndigits > 1)
	{
		*dest++					= '.';
		uint32_t	temp		= ndigits - 1;
		while (temp > 0)
		{	*dest++				= *digits++;
			temp--;
		}
	}

	*dest++						= 'e';
	char	sign				= ((K + ndigits - 1) < 0) ? '-' : '+';
	*dest++						= sign;

	uint64_t		cent		= 0;

	if(exp > 99)
	{	cent					= exp / 100;
		*dest++					= (uint8_t)cent + '0';
		exp						-= cent * 100;
	}
	if(exp > 9)
	{
		uint64_t	dec			= exp / 10;
		*dest++					= (uint8_t)dec + '0';
		exp						-= dec * 10;
	}else
		if(cent)
		{
			*dest++				= '0';
		}

	*dest++						= exp % 10 + '0';

	return (uint8_t)(dest - beg);
}

static int _dal_filter_spec_values(double fp, char* dest)
{
	if(fp == 0.0)
	{	*dest					= '0';
		return 1;
	}

	uint64_t	bits			= _dal_double_get_bits(fp);

	bool_t		nan				= (bits & DAL_EXP_MASK) == DAL_EXP_MASK;

	if(!nan)
	{	return 0;
	}

	if(bits & DAL_FRAC_MASK)
	{
		*dest++ = 'n'; *dest++ = 'a'; *dest++ = 'n';
	}else
	{
		*dest++ = 'i'; *dest++ = 'n'; *dest++ = 'f';
	}
	return 3;
}

void	dal_dtoa(double d, char* dest, uint32_t* len)
{
	char		digits[18];

	uint32_t	str_len			= 0;
	bool_t		neg				= FALSE;

	if(_dal_double_get_bits(d) & DAL_SIGN_MASK)
	{	*dest++					= '-';
		str_len++;
		neg						= TRUE;
	}

	uint32_t	spec			= _dal_filter_spec_values(d, dest);

	if(spec)
	{
		if (len != NULL)		*len	= str_len + spec;
		return;
	}

	int32_t		K				= 0;
	uint32_t	ndigits			= _dal_grisu2(d, digits, &K);

	str_len						+= _dal_emit_digits(digits, ndigits, dest, K, neg);
	if (len != NULL)			*len	= str_len;
	return;
}
*/

// Таблица подстановок для генерации двух цифр за одну операцию
static const char _DAL_DIGITS_LUT[200] =
{
	'0','0','0','1','0','2','0','3','0','4','0','5','0','6','0','7','0','8','0','9',
	'1','0','1','1','1','2','1','3','1','4','1','5','1','6','1','7','1','8','1','9',
	'2','0','2','1','2','2','2','3','2','4','2','5','2','6','2','7','2','8','2','9',
	'3','0','3','1','3','2','3','3','3','4','3','5','3','6','3','7','3','8','3','9',
	'4','0','4','1','4','2','4','3','4','4','4','5','4','6','4','7','4','8','4','9',
	'5','0','5','1','5','2','5','3','5','4','5','5','5','6','5','7','5','8','5','9',
	'6','0','6','1','6','2','6','3','6','4','6','5','6','6','6','7','6','8','6','9',
	'7','0','7','1','7','2','7','3','7','4','7','5','7','6','7','7','7','8','7','9',
	'8','0','8','1','8','2','8','3','8','4','8','5','8','6','8','7','8','8','8','9',
	'9','0','9','1','9','2','9','3','9','4','9','5','9','6','9','7','9','8','9','9'
};

// Быстрый доступ к степеням 10 (максимум до 15 знаков для double)
static const double _DAL_POWERS_OF_10[] =
{
	1.0, 10.0, 100.0, 1000.0, 10000.0, 100000.0, 1000000.0, 
	10000000.0, 100000000.0, 1000000000.0, 10000000000.0, 
	100000000000.0, 1000000000000.0, 10000000000000.0, 
	100000000000000.0, 1000000000000000.0
};

void dal_dtoa(double d, char* dest, uint32_t* len)
{
	char*			start		= dest;
	const double	fracDigits	= 12;

	// Быстрая проверка на NaN и Inf через побитовый анализ IEEE 754
	union
	{
		double d;
		uint64_t u;
	}bits	= { d };

	uint32_t	exp			= (uint32_t)((bits.u >> 52) & 0x7FF);
	uint64_t	mantissa	= bits.u & 0xFFFFFFFFFFFFULL;

	if (exp == 0x7FF)
	{
		if (mantissa != 0)
		{	// Это NaN (знак обычно игнорируется)
			*dest++ = 'n'; *dest++ = 'a'; *dest++ = 'n';
		}else
		{	// Это бесконечность. Проверяем знак из старшего бита
			if (bits.u >> 63)	*dest++ = '-';
			*dest++ = 'i'; *dest++ = 'n'; *dest++ = 'f';
		}
		*len	= (uint32_t)(dest - start);
		return;
	}

	// Обработка знака для обычных чисел
	if (d < 0)
	{
		*dest++	= '-';
		d		= -d;
	}

	// Выделяем целую и дробную части
	// Защита от выхода за пределы массива степеней (макс 15)
	uint8_t		targetPrecision	= (fracDigits > 15) ? 15 : fracDigits;
	uint64_t	intPart			= (uint64_t)d;
	double		fracPart		= d - (double)intPart;
	double		multiplier		= _DAL_POWERS_OF_10[targetPrecision];
	uint64_t	fracInt			= (uint64_t)(fracPart * multiplier + 0.5);
	// Обработка переполнения при округлении (например, 0.99999... -> 1.0)
	if (fracInt >= (uint64_t)multiplier)
	{
		intPart++;
		fracInt	= 0;
	}

	// Временный буфер для разворота целой части (максимум 20 знаков для uint64_t)
	char	temp[24];
	char*	p			= temp + 24;
	
	while (intPart >= 100)
	{
		uint32_t	rem	= (uint32_t)(intPart % 100);
		intPart			/= 100;
		p				-= 2;
		p[0]			= _DAL_DIGITS_LUT[rem * 2];
		p[1]			= _DAL_DIGITS_LUT[rem * 2 + 1];
	}

	if (intPart >= 10)
	{
		p		-= 2;
		p[0]	= _DAL_DIGITS_LUT[intPart * 2];
		p[1]	= _DAL_DIGITS_LUT[intPart * 2 + 1];
	}else
	{
		*--p	= (char)('0' + intPart);
	}

	// Копируем целую часть в dest
	uint32_t	intLen	= (uint32_t)((temp + 24) - p);
	for (uint32_t i = 0; i < intLen; i++)
	{
		*dest++ = *p++;
	}

	*dest++ = '.';

	// 3. Быстрое удаление незначащих нулей в дробной части
	uint32_t	fracLen	= targetPrecision;
	if (fracInt == 0)
	{
		fracLen	= 1; // Если дробь нулевая, оставляем ".0"
	}else
	{// Проверяем и отсекаем группы по 8, 4, 2 и 1 нулю за раз
		if (fracLen >= 9 && (fracInt % 100000000ULL == 0))	{ fracInt	/= 100000000ULL;	fracLen	-= 8; }
		if (fracLen >= 5 && (fracInt % 10000ULL == 0))		{ fracInt	/= 10000ULL;		fracLen	-= 4; }
		if (fracLen >= 3 && (fracInt % 100ULL == 0))		{ fracInt	/= 100ULL;			fracLen	-= 2; }
		if (fracLen >= 2 && (fracInt % 10ULL == 0))			{ fracInt	/= 10ULL;			fracLen	-= 1; }
		if (fracLen == 0)	fracLen = 1;
	}

	// 4. Вывод ДРОБНОЙ части (слева направо в dest)
	char		fracBuf[24];
	char*		fP		= fracBuf + 24;
	uint32_t	digits	= fracLen;

	// Разворачиваем значащую часть числа
	while (fracInt >= 100)
	{
		uint32_t	rem	= (uint32_t)(fracInt % 100);
		fracInt			/= 100;
		fP				-= 2;
		fP[0]			= _DAL_DIGITS_LUT[rem * 2];
		fP[1]			= _DAL_DIGITS_LUT[rem * 2 + 1];
	}
	if (fracInt >= 10)
	{
		fP				-= 2;
		fP[0]			= _DAL_DIGITS_LUT[fracInt * 2];
		fP[1]			= _DAL_DIGITS_LUT[fracInt * 2 + 1];
	}else
		if (fracInt > 0 || fP == fracBuf + 24)
		{
			*--fP		= (char)('0' + fracInt);
		}

	// Выравниваем ведущие нули, если число было маленьким (например, 0.0098)
	uint32_t	actualDigits	= (uint32_t)((fracBuf + 24) - fP);
	while (digits > actualDigits)
	{
		*dest++		= '0';
		digits--;
	}

	// Копируем оставшуюся значащую часть
	while (digits > 0)
	{
		*dest++	= *fP++;
		digits--;
	}

	*len = (uint32_t)(dest - start);
}